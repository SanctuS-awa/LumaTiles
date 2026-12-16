#include "Startup.h"
#include <sddl.h>
#include <taskschd.h>
#include <wrl/client.h>

namespace dock::startup {
namespace {
using Microsoft::WRL::ComPtr;
using detail::samePath;
using detail::Login;
constexpr auto source=L"LumaTiles.Login";

struct Text {
    BSTR value{};
    Text()=default;
    explicit Text(const wchar_t* s):value(SysAllocString(s)){}
    ~Text(){SysFreeString(value);}
    Text(const Text&)=delete;
    Text& operator=(const Text&)=delete;
    std::wstring_view view()const{return value?std::wstring_view(value,SysStringLen(value)):std::wstring_view{};}
};

std::wstring currentUser(){
    HANDLE token{};
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token))return {};
    alignas(TOKEN_USER) BYTE buffer[sizeof(TOKEN_USER)+SECURITY_MAX_SID_SIZE]{};
    DWORD bytes{};
    const BOOL ok=GetTokenInformation(token,TokenUser,buffer,sizeof(buffer),&bytes);
    CloseHandle(token);
    LPWSTR text{};
    if(!ok||!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer)->User.Sid,&text))return {};
    std::wstring sid(text);
    LocalFree(text);
    return sid;
}

// One visible, per-user logon task. No service, saved password or elevation.
// Only connect on an explicit settings read/change or a legacy login.
class LoginTask {
    std::wstring sid=currentUser();
    Text name{(L"LumaTiles - "+sid).c_str()};
    ComPtr<ITaskService> scheduler;
    ComPtr<ITaskFolder> folder;

    bool connect(){
        if(folder)return true;
        if(sid.empty()||!name.value)return false;
        VARIANT empty{};
        Text root(L"\\");
        scheduler.Reset();
        return SUCCEEDED(CoCreateInstance(CLSID_TaskScheduler,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&scheduler)))&&
               SUCCEEDED(scheduler->Connect(empty,empty,empty,empty))&&
               SUCCEEDED(scheduler->GetFolder(root.value,&folder));
    }

public:
    bool read(Login& result){
        result={};
        if(!connect())return false;
        ComPtr<IRegisteredTask> task;
        const HRESULT hr=folder->GetTask(name.value,&task);
        if(hr==HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND))return true;
        if(FAILED(hr))return false;
        ComPtr<ITaskDefinition> def;
        ComPtr<IRegistrationInfo> info;
        ComPtr<IActionCollection> actions;
        ComPtr<IAction> action;
        ComPtr<IExecAction> exec;
        ComPtr<ITriggerCollection> triggers;
        ComPtr<ITrigger> trigger;
        ComPtr<IPrincipal> principal;
        TASK_RUNLEVEL_TYPE level{};
        TASK_LOGON_TYPE login{};
        TASK_TRIGGER_TYPE2 kind{};
        LONG count{};
        VARIANT_BOOL active{},triggerActive{};
        Text owner,path,args;
        if(FAILED(task->get_Definition(&def))||FAILED(def->get_RegistrationInfo(&info))||
           FAILED(info->get_Source(&owner.value))||owner.view()!=source||
           FAILED(def->get_Principal(&principal))||FAILED(principal->get_RunLevel(&level))||level!=TASK_RUNLEVEL_LUA||
           FAILED(principal->get_LogonType(&login))||login!=TASK_LOGON_INTERACTIVE_TOKEN||
           FAILED(def->get_Triggers(&triggers))||FAILED(triggers->get_Count(&count))||count!=1||
           FAILED(triggers->get_Item(1,&trigger))||FAILED(trigger->get_Type(&kind))||kind!=TASK_TRIGGER_LOGON||
           FAILED(trigger->get_Enabled(&triggerActive))||FAILED(task->get_Enabled(&active))||
           FAILED(def->get_Actions(&actions))||FAILED(actions->get_Count(&count))||count!=1||
           FAILED(actions->get_Item(1,&action))||FAILED(action.As(&exec))||
           FAILED(exec->get_Arguments(&args.value))||args.view()!=L"--startup"||
           FAILED(exec->get_Path(&path.value))||!detail::validExecutable(path.view()))return false;
        result.path=path.view();
        result.active=active&&triggerActive;
        return true;
    }
    bool remove(std::wstring_view path){
        Login current;
        return read(current)&&samePath(current.path,path)&&
               SUCCEEDED(folder->DeleteTask(name.value,0))&&read(current)&&current.path.empty();
    }
    bool put(std::wstring_view path,bool create,bool active=true){
        if(!connect()||!detail::validExecutable(path))return false;
        ComPtr<ITaskDefinition> def;
        ComPtr<IRegistrationInfo> info;
        ComPtr<IPrincipal> principal;
        ComPtr<ITaskSettings> settings;
        ComPtr<ITriggerCollection> triggers;
        ComPtr<ITrigger> trigger;
        ComPtr<ILogonTrigger> logon;
        ComPtr<IActionCollection> actions;
        ComPtr<IAction> action;
        ComPtr<IExecAction> exec;
        ComPtr<IRegisteredTask> task;
        Text owner(source),user(sid.c_str()),description(L"登录 Windows 后启动 LumaTiles 桌面小组件。可在 LumaTiles 设置中关闭。"),
             duration(L"PT0S"),exe(std::wstring(path).c_str()),arg(L"--startup");
        if(!user.value||!exe.value||!arg.value||!owner.value||!duration.value)return false;
        if(FAILED(scheduler->NewTask(0,&def))||
           FAILED(def->get_RegistrationInfo(&info))||FAILED(info->put_Source(owner.value))||
           FAILED(info->put_Description(description.value))||
           FAILED(def->get_Principal(&principal))||FAILED(principal->put_UserId(user.value))||
           FAILED(principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN))||
           FAILED(principal->put_RunLevel(TASK_RUNLEVEL_LUA))||
           FAILED(def->get_Settings(&settings))||
           FAILED(settings->put_Enabled(active?VARIANT_TRUE:VARIANT_FALSE))||
           FAILED(settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE))||
           FAILED(settings->put_StopIfGoingOnBatteries(VARIANT_FALSE))||
           FAILED(settings->put_ExecutionTimeLimit(duration.value))||
           FAILED(settings->put_MultipleInstances(TASK_INSTANCES_IGNORE_NEW))||
           FAILED(def->get_Triggers(&triggers))||FAILED(triggers->Create(TASK_TRIGGER_LOGON,&trigger))||
           FAILED(trigger.As(&logon))||FAILED(logon->put_UserId(user.value))||
           FAILED(def->get_Actions(&actions))||FAILED(actions->Create(TASK_ACTION_EXEC,&action))||
           FAILED(action.As(&exec))||FAILED(exec->put_Path(exe.value))||FAILED(exec->put_Arguments(arg.value)))return false;
        VARIANT account{},empty{};
        account.vt=VT_BSTR;
        account.bstrVal=user.value;
        return SUCCEEDED(folder->RegisterTaskDefinition(name.value,def.Get(),create?TASK_CREATE:TASK_UPDATE,
                         account,empty,TASK_LOGON_INTERACTIVE_TOKEN,empty,&task));
    }
};
} // namespace

Mode mode(){
    const auto path=detail::executable();
    if(!detail::validExecutable(path))return Mode::Off;
    LoginTask task;
    Login state;
    if(task.read(state)&&state.active&&samePath(state.path,path))return Mode::Logon;
    return detail::enabled(detail::RunEntry{},path)?Mode::Run:Mode::Off;
}
bool setEnabled(bool on){
    detail::RunEntry entry;
    LoginTask task;
    return detail::configure(entry,task,detail::executable(),on);
}
bool hasLegacyEntry(){
    return detail::enabled(detail::RunEntry{},detail::executable());
}
void migrateLogin(){
    detail::RunEntry entry;
    LoginTask task;
    detail::configure(entry,task,detail::executable(),true,true);
}
} // namespace dock::startup

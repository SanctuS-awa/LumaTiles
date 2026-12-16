#pragma once
#include <windows.h>
#include <string>
#include <string_view>

namespace dock::startup {
enum class Mode { Off, Run, Logon };
Mode mode();
bool setEnabled(bool on);
bool hasLegacyEntry();
void migrateLogin();

namespace detail {
inline constexpr wchar_t runKey[]=LR"(Software\Microsoft\Windows\CurrentVersion\Run)";
inline constexpr wchar_t valueName[]=L"LumaTiles";
inline constexpr std::wstring_view tail=L"\" --startup";
inline constexpr size_t commandLimit=260;

inline bool samePath(std::wstring_view a,std::wstring_view b){
    return a.size()==b.size()&&CompareStringOrdinal(a.data(),int(a.size()),b.data(),int(b.size()),TRUE)==CSTR_EQUAL;
}
inline bool validExecutable(std::wstring_view path){
    if(path.empty()||path.size()>commandLimit-1-tail.size())return false;
    for(wchar_t ch:path)if(ch<32||ch==L'"'||ch==L'/')return false;
    const auto slash=path.rfind(L'\\');
    if(slash==path.npos||!samePath(path.substr(slash+1),L"LumaTiles.exe"))return false;
    const bool drive=(path[0]>=L'A'&&path[0]<=L'Z')||(path[0]>=L'a'&&path[0]<=L'z');
    if(drive&&path.substr(1,2)==L":\\")return true;
    // An absolute network path includes both a server and a share.
    if(!path.starts_with(L"\\\\"))return false;
    const auto server=path.find(L'\\',2);
    return server!=path.npos&&server>2&&server+1<slash;
}
inline std::wstring_view executableOf(std::wstring_view line){
    if(line.size()<=tail.size()+1||line.front()!=L'"'||!line.ends_with(tail))return {};
    const auto path=line.substr(1,line.size()-1-tail.size());
    return validExecutable(path)?path:std::wstring_view{};
}
inline std::wstring executable(){
    wchar_t buffer[commandLimit+1]{};
    const DWORD size=GetModuleFileNameW(nullptr,buffer,DWORD(commandLimit+1));
    return size&&size<=commandLimit?std::wstring(buffer,size):std::wstring{};
}

struct RunEntry {
    // An empty result denotes a missing value. A malformed or inaccessible
    // value blocks changes, even when its registry name matches ours.
    bool read(std::wstring& result) const {
        result.clear();
        wchar_t line[commandLimit+1]{};
        DWORD count=sizeof line;
        const auto status=RegGetValueW(HKEY_CURRENT_USER,runKey,valueName,RRF_RT_REG_SZ|RRF_NOEXPAND,
                                       nullptr,line,&count);
        if(status==ERROR_FILE_NOT_FOUND||status==ERROR_PATH_NOT_FOUND)return true;
        if(status!=ERROR_SUCCESS||count<2*sizeof(wchar_t)||count%sizeof(wchar_t))return false;
        result.assign(line,count/sizeof(wchar_t)-1);
        return result.find(L'\0')==result.npos;
    }
    bool write(const std::wstring& line) const {
        return RegSetKeyValueW(HKEY_CURRENT_USER,runKey,valueName,REG_SZ,line.c_str(),
                               DWORD((line.size()+1)*sizeof(wchar_t)))==ERROR_SUCCESS;
    }
    bool erase() const {
        return RegDeleteKeyValueW(HKEY_CURRENT_USER,runKey,valueName)==ERROR_SUCCESS;
    }
};

inline bool enabled(const auto& entry,std::wstring_view path){
    std::wstring line;
    return validExecutable(path)&&entry.read(line)&&samePath(executableOf(line),path);
}
inline bool change(auto& entry,std::wstring_view path,bool on){
    std::wstring current;
    if(!validExecutable(path)||!entry.read(current))return false;
    const auto previous=executableOf(current);
    const bool ours=samePath(previous,path);
    if(!on){
        if(current.empty())return true;
        return ours&&entry.erase()&&entry.read(current)&&current.empty();
    }
    if(ours)return true;
    // Only an explicit opt-in may transfer a known LumaTiles registration
    // from a previous location. Never replace an unrelated command.
    if(!current.empty()&&previous.empty())return false;
    std::wstring command=L"\"";
    command+=path;
    command+=tail;
    return entry.write(command)&&enabled(entry,path);
}
struct Login {
    std::wstring path;
    bool active=false;
};

// Only migrate a Run entry which actually started this copy. A disabled or
// unrelated scheduled task must never be re-enabled by a background launch.
inline bool configure(auto& entry,auto& task,std::wstring_view path,bool on,bool migrate=false){
    if(!validExecutable(path))return false;
    std::wstring command;
    const bool readable=entry.read(command);
    const bool legacy=readable&&samePath(executableOf(command),path);
    if(migrate&&!legacy)return false;
    Login before;
    const bool available=task.read(before);
    const bool ours=available&&samePath(before.path,path);
    if(!on){
        // Never remove a different installation's entry on uninstall.
        if(legacy&&!change(entry,path,false))return false;
        if(ours&&!task.remove(path))return false;
        return (readable||ours)&&(available||legacy);
    }
    if(!readable||(!command.empty()&&executableOf(command).empty()))return false;
    if(migrate&&(!available||(!before.path.empty()&&(!ours||!before.active))))return false;
    if(!available)return !migrate&&change(entry,path,true);
    const bool create=before.path.empty();
    const bool replace=!ours||!before.active;
    if(replace&&!task.put(path,create))
        return !migrate&&create&&change(entry,path,true);

    Login after;
    const bool verified=task.read(after)&&after.active&&samePath(after.path,path);
    if(verified){
        if(command.empty())return true;
        // Recheck the old command immediately before handing over to the task.
        std::wstring current;
        if(entry.read(current)&&current==command&&entry.erase()){
            // A successful deletion followed by an unavailable key must
            // leave the verified login task in place.
            if(!entry.read(current)||current!=command)return true;
        }
    }
    if(replace){
        if(create)task.remove(path);
        else task.put(before.path,false,before.active);
    }
    return false;
}
} // namespace detail
} // namespace dock::startup

// Launch only our own test instances on a private Win32 desktop, never switch
// desktops and never read or change any user's profile or startup registration.
// Clock starts just before CreateProcessW. A positive GlassFrame is assigned
// by Card::draw after DXGI Present succeeds, not when the HWND is first shown.
// This measures submission, not monitor scanout or Explorer's dispatch delay.
#include <windows.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs=std::filesystem;
using Clock=std::chrono::steady_clock;
constexpr PCWSTR names[]={L"LumaWidgets.Clock",L"LumaWidgets.Calendar",
                          L"LumaWidgets.Weather",L"LumaWidgets.Music"};
constexpr unsigned all=(1u<<std::size(names))-1;
void require(bool condition, const char* what){
    if(!condition)throw std::runtime_error(what);
}
struct Desktop {
    std::wstring name=L"LumaTiles_login_"+std::to_wstring(GetCurrentProcessId())+
                       L"_"+std::to_wstring(GetTickCount64());
    HDESK original=GetThreadDesktop(GetCurrentThreadId());
    HDESK handle=CreateDesktopW(name.c_str(),nullptr,nullptr,0,DESKTOP_CREATEWINDOW|
        DESKTOP_ENUMERATE|DESKTOP_READOBJECTS|DESKTOP_WRITEOBJECTS,nullptr);
    ~Desktop(){
        if(handle){SetThreadDesktop(original);CloseDesktop(handle);}
    }
};
struct Sample {
    DWORD pid;
    HWND host{};
    bool settings=false;
    unsigned visible=0,painted=0,wallpaper=0;
    static BOOL CALLBACK inspect(HWND w,LPARAM data){
        auto& item=*reinterpret_cast<Sample*>(data);
        DWORD pid{};
        if(!GetWindowThreadProcessId(w,&pid)||pid!=item.pid)return TRUE;
        wchar_t cls[80]{};
        GetClassNameW(w,cls,80);
        if(!wcscmp(cls,L"LumaDock.Window"))item.host=w;
        if(!IsWindowVisible(w))return TRUE;
        if(!wcscmp(cls,L"LumaTiles.Settings"))item.settings=true;
        if(wcscmp(cls,L"LumaWidgets.Card")||IsIconic(w))return TRUE;
        wchar_t title[80]{};
        GetWindowTextW(w,title,80);
        for(unsigned i=0;i<std::size(names);++i){
            if(wcscmp(title,names[i]))continue;
            item.visible|=1u<<i;
            if(GetPropW(w,L"GlassFrame")){
                item.painted|=1u<<i;
                if(GetPropW(w,L"HasWallpaper"))item.wallpaper|=1u<<i;
            }
        }
        return TRUE;
    }
};
struct Process {
    PROCESS_INFORMATION info{};
    HWND host{};
    bool close(){
        DWORD pid{},code{};
        return host&&GetWindowThreadProcessId(host,&pid)&&pid==info.dwProcessId&&
               WaitForSingleObject(info.hProcess,0)==WAIT_TIMEOUT&&PostMessageW(host,WM_CLOSE,0,0)&&
               WaitForSingleObject(info.hProcess,8000)==WAIT_OBJECT_0&&
               GetExitCodeProcess(info.hProcess,&code)&&code==0;
    }
    ~Process(){
        if(info.hThread)CloseHandle(info.hThread);
        if(info.hProcess){
            if(WaitForSingleObject(info.hProcess,0)==WAIT_TIMEOUT)close();
            CloseHandle(info.hProcess);
        }
    }
};
struct Times {
    double host=-1,shown=-1,first=-1,complete=-1,wallpaper=-1;
    std::array<double,std::size(names)> card{-1,-1,-1,-1};
};
Times launch(const fs::path& exe, const fs::path& dir, Desktop& desktop,HANDLE timer){
    require(fs::create_directory(dir),"existing profile path");
    auto command=L"\""+exe.wstring()+L"\" --test --startup \"--data-dir="+dir.wstring()+L"\"";
    auto cwd=exe.parent_path();
    STARTUPINFOW si{sizeof(si)};
    si.lpDesktop=desktop.name.data();
    Process child;
    Times t;
    const auto start=Clock::now();
    require(CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,
            cwd.c_str(),&si,&child.info),"CreateProcessW");
    const auto elapsed=[&]{return std::chrono::duration<double,std::milli>(Clock::now()-start).count();};
    for(;;){
        require(WaitForSingleObject(child.info.hProcess,0)==WAIT_TIMEOUT,"premature child exit");
        Sample s{child.info.dwProcessId};
        // A brand new desktop can be empty until the child creates its HWND.
        // GetTopWindow walks only our probe thread's private desktop.
        int remaining=128;
        for(HWND w=GetTopWindow(nullptr);w&&remaining-->0;w=GetWindow(w,GW_HWNDNEXT))
            Sample::inspect(w,LPARAM(&s));
        const double ms=elapsed();
        if(s.host){child.host=s.host;if(t.host<0)t.host=ms;}
        require(!s.settings,"unexpected open settings on --startup");
        if(s.visible&&t.shown<0)t.shown=ms;
        if(s.painted&&t.first<0)t.first=ms;
        if(s.painted==all&&t.complete<0)t.complete=ms;
        if(s.wallpaper==all&&t.wallpaper<0)t.wallpaper=ms;
        for(unsigned i=0;i<t.card.size();++i)
            if((s.painted&(1u<<i))&&t.card[i]<0)t.card[i]=ms;
        // Check a little longer for a late settings popup and for wallpaper
        // replacing a provisional first frame. Opaque mode has no wallpaper.
        if(t.complete>=0&&ms-t.complete>=(t.wallpaper>=0?200:1800)){
            require(s.painted==all,"card disappeared after startup");
            break;
        }
        if(ms>20000){
            std::cerr<<"presented mask "<<s.painted<<" expected "<<all<<std::endl;
            throw std::runtime_error("startup timed out");
        }
        LARGE_INTEGER due{};
        due.QuadPart=t.complete>=0&&t.wallpaper>=0?-100000:-10000;
        require(SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE)&&
                WaitForSingleObject(timer,2000)==WAIT_OBJECT_0,"sampling timer");
    }
    require(child.close(),"WM_CLOSE or exit status");
    require(fs::is_regular_file(dir/L"widgets.dat"),"isolated state missing");
    return t;
}
int wmain(int argc,wchar_t** argv){
    try{
        require(argc==3||argc==4,"usage: login_speed_probe.exe path/to/LumaTiles.exe new-output-folder [1..30]");
        const auto exe=fs::absolute(argv[1]).lexically_normal();
        const auto root=fs::absolute(argv[2]).lexically_normal();
        const int count=argc==4?std::stoi(argv[3]):5;
        require(count>=1&&count<=30,"repetition count out of bounds");
        require(fs::is_regular_file(exe)&&!_wcsicmp(exe.filename().c_str(),L"LumaTiles.exe"),"exe path");
        require(fs::create_directories(root),"refusing an existing output folder");
        Desktop desktop;
        require(desktop.handle&&SetThreadDesktop(desktop.handle),"cannot join private test desktop");
        auto timer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                         TIMER_MODIFY_STATE|SYNCHRONIZE);
        require(timer,"high resolution timer unavailable");
        std::ofstream csv(root/L"times.csv");
        require(csv.good(),"cannot write times.csv");
        std::vector<Times> runs;
        for(auto* out:{static_cast<std::ostream*>(&csv),&std::cout}){
            *out<<std::fixed<<std::setprecision(2)
                <<"run,host_ms,shown_ms,first_ms,all_ms,wallpaper_ms,clock_ms,calendar_ms,weather_ms,music_ms"<<std::endl;
        }
        for(int i=1;i<=count;++i){
            const auto t=launch(exe,root/std::to_wstring(i),desktop,timer);
            runs.push_back(t);
            for(auto* out:{static_cast<std::ostream*>(&csv),&std::cout}){
                *out<<i<<','<<t.host<<','<<t.shown<<','<<t.first<<','<<t.complete<<','<<t.wallpaper;
                for(auto ms:t.card)*out<<','<<ms;
                *out<<std::endl;
            }
        }
        CloseHandle(timer);
        const auto median=[&](double Times::*field){
            std::vector<double> values;
            for(auto& t:runs)values.push_back(t.*field);
            std::sort(values.begin(),values.end());
            return .5*(values[(count-1)/2]+values[count/2]);
        };
        std::cout<<"PASS "<<count<<" private launches, no settings, clean exits. Median ms: host="
                 <<median(&Times::host)<<" shown="<<median(&Times::shown)<<" first="<<median(&Times::first)
                 <<" all="<<median(&Times::complete)<<" wallpaper="<<median(&Times::wallpaper)<<std::endl;
        return 0;
    }catch(const std::exception& ex){
        std::cerr<<"FAIL "<<ex.what()<<std::endl;
        return 1;
    }
}

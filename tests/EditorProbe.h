#pragma once
// All gestures are messages to this probe's own child process. Never move
// the system cursor or deliver keyboard events to another application.
#include "../src/widgets/Storage.h"
#include "../src/widgets/Layout.h"
#include "WindowCapture.h"
#include "DockShell.h"
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
namespace fs=std::filesystem;
using namespace widgets;
constexpr auto libraryClass=L"LumaTiles.Library";
constexpr auto clockTitle=L"LumaWidgets.Clock",weatherTitle=L"LumaWidgets.Weather";
constexpr int editDesktop=240,done=1305,catalog=1301,layouts=1302;
constexpr int showAgenda=201,showDevices=239;
constexpr int stackSwitch=5100,pinnedPage=5140,layoutName=5050,saveLayout=5051,applyLayout=5060;
constexpr auto workLayout=L"双城",focusLayout=L"专注";
std::ofstream logFile;
void note(const std::string& line){
    if(logFile)logFile<<line<<std::endl;
    std::cout<<line<<std::endl;
}
void require(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
POINT center(RECT r){return {(r.left+r.right)/2,(r.top+r.bottom)/2};}
bool same(RECT a,RECT b){return EqualRect(&a,&b)!=FALSE;}
bool overlaps(RECT a,RECT b){RECT r{};return IntersectRect(&r,&a,&b)!=FALSE;}

class Child {
    HANDLE process{};
    DWORD pid{};
    const fs::path& folder;
public:
    Child(const fs::path& exe,const fs::path& dir,bool forecastFixture=false):folder(dir){
        auto cmd=L"\""+exe.wstring()+L"\" \"--data-dir="+dir.wstring()+L"\" --test --defer-weather";
        if(forecastFixture)cmd+=L" --preview";
        STARTUPINFOW si{};si.cb=sizeof(si);
        PROCESS_INFORMATION pi{};
        require(CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,FALSE,0,nullptr,
                               exe.parent_path().c_str(),&si,&pi)!=FALSE,"launch app");
        CloseHandle(pi.hThread);
        process=pi.hProcess;pid=pi.dwProcessId;
        note("Started LumaTiles PID "+std::to_string(pid));
    }
    Child(const Child&)=delete;
    Child& operator=(const Child&)=delete;
    ~Child(){
        if(auto w=dock()){
            PostMessageW(w,WM_CLOSE,0,0);
            WaitForSingleObject(process,5000);
        }
        CloseHandle(process);
    }
    bool owns(HWND w) const{
        DWORD id{};
        return w&&GetWindowThreadProcessId(w,&id)&&id==pid&&WaitForSingleObject(process,0)==WAIT_TIMEOUT;
    }
    HWND find(PCWSTR cls,PCWSTR title=nullptr,bool visible=true) const{
        HWND w{};
        while((w=FindWindowExW(nullptr,w,cls,title)))if(owns(w)&&(!visible||IsWindowVisible(w)))return w;
        return nullptr;
    }
    HWND dock() const{return find(L"LumaDock.Window",nullptr,false);}
    HWND card(PCWSTR title) const{return find(L"LumaWidgets.Card",title);}
    HWND settings() const{return find(L"LumaTiles.Settings");}
    HWND panel() const{
        auto owner=settings();
        return owner?FindWindowExW(owner,nullptr,libraryClass,nullptr):nullptr;
    }
    void until(const char* what,auto ready) const{
        const auto end=GetTickCount64()+15000;
        do{
            if(ready())return;
            if(WaitForSingleObject(process,35)!=WAIT_TIMEOUT){
                DWORD result=0;
                GetExitCodeProcess(process,&result);
                throw std::runtime_error(std::string("child exit ")+std::to_string(result)+" during "+what);
            }
        }while(GetTickCount64()<end);
        throw std::runtime_error(std::string("timeout: ")+what);
    }
    State expect(const char* what,auto predicate) const{
        State s;
        until(what,[&]{return loadState(folder,s)&&predicate(s);});
        note(std::string("PASS ")+what);
        return s;
    }
    LRESULT send(HWND w,UINT msg,WPARAM wp=0,LPARAM lp=0) const{
        DWORD_PTR result{};
        require(owns(w)&&SendMessageTimeoutW(w,msg,wp,lp,SMTO_ABORTIFHUNG|SMTO_BLOCK,8000,&result),
                "send to isolated child");
        return LRESULT(result);
    }
    HWND control(int id) const{
        HWND w{};
        until(("library control "+std::to_string(id)).c_str(),[&]{
            auto parent=id>=1300&&id<=done?settings():panel();
            return parent&&owns(w=GetDlgItem(parent,id))&&IsWindowVisible(w)&&IsWindowEnabled(w);
        });
        return w;
    }
    void click(int id) const{send(control(id),BM_CLICK);}
    void open() const{
        until("host ready",[&]{return dock()&&find(L"LumaWidgets.Card",clockTitle,false);});
        send(dock(),WM_COMMAND,editDesktop);
        click(catalog);
        control(done);
        control(stackSwitch);
        require(panel()&&!find(libraryClass),"library must be embedded in settings");
        note("PASS open fixed groups in settings");
    }
    void finishEditing() const{
        click(done);
        until("done leaves desktop running",[&]{return !panel()&&dock();});
    }
    void close() const{
        if(panel())finishEditing();
        send(dock(),WM_CLOSE);
        DWORD code{};
        require(WaitForSingleObject(process,10000)==WAIT_OBJECT_0&&
                GetExitCodeProcess(process,&code)&&!code,"clean exit");
    }
    RECT rect(HWND w) const{
        RECT r{};
        require(owns(w)&&GetWindowRect(w,&r)&&!IsRectEmpty(&r),"owned window bounds");
        return r;
    }
    RECT body(HWND w) const{
        auto r=rect(w);
        const auto pad=MulDiv(margin,r.bottom-r.top,side+2*margin);
        InflateRect(&r,-pad,-pad);
        return r;
    }
    void tap(HWND w,int x,int y) const{
        auto r=rect(w);
        auto pxAt=[&](int v){return MulDiv(margin+v,r.bottom-r.top,side+2*margin);};
        auto p=MAKELPARAM(pxAt(x),pxAt(y));
        // Queue the click as one input sequence. Synchronous sends can be
        // dispatched recursively inside an unfinished window move. They
        // can also mix in a move from the real cursor at capture time.
        require(owns(w)&&PostMessageW(w,WM_MOUSEMOVE,0,p)&&
                PostMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,p)&&PostMessageW(w,WM_LBUTTONUP,0,p),
                "queue owned card click");
    }
    void drag(HWND w,POINT dest,bool cancel=false) const{
        auto local=[&](POINT p){
            require(owns(w)&&ScreenToClient(w,&p),"map drag point");
            return MAKELPARAM(p.x,p.y);
        };
        const auto start=center(rect(w));
        send(w,WM_MOUSEMOVE,0,local(start));
        send(w,WM_LBUTTONDOWN,MK_LBUTTON,local(start));
        for(int i=1;i<=4;++i){
            POINT p{start.x+MulDiv(dest.x-start.x,i,4),start.y+MulDiv(dest.y-start.y,i,4)};
            send(w,WM_MOUSEMOVE,MK_LBUTTON,local(p));
        }
        if(cancel){
            auto ghost=body(w);
            require(PtInRect(&ghost,dest)!=FALSE,"card reached preview before cancellation");
            send(w,WM_CANCELMODE);
        }
        // A release arriving after cancellation must not commit the preview.
        send(w,WM_LBUTTONUP,0,local(dest));
    }
    void save(PCWSTR name) const{
        click(layouts);
        send(control(layoutName),WM_SETTEXT,0,reinterpret_cast<LPARAM>(name));
        click(saveLayout);
    }
    void capture(PCWSTR filename) const{
        Sleep(250);
        window_probe::capture(*this,settings(),folder/filename);
        note("PASS captured isolated library window");
    }
};
}

#include "App.h"
#include <wtsapi32.h>
#include <commctrl.h>

#include <fstream>
#include <stdexcept>

namespace widgets {
static HWND listener;
static void CALLBACK foreground(HWINEVENTHOOK,DWORD,HWND hwnd,LONG,LONG,DWORD,DWORD){
    if(listener && hwnd)PostMessageW(listener,changed,0,LPARAM(hwnd));
}
void App::preferences(){
    BOOL animation=TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animation,0);
    reduced=!animation;
    HIGHCONTRASTW h{sizeof(h)};
    contrast=SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(h),&h,0) && (h.dwFlags&HCF_HIGHCONTRASTON);
    DWORD t=1,bytes=sizeof(t);
    RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"EnableTransparency",RRF_RT_REG_DWORD,nullptr,&t,&bytes);
    opaque=contrast||!t;
}
void App::resetGraphics(luma::Renderer& renderer){
    if(awake)++rebuilds;
    backgrounds.clear();
    for(auto& c:cards)c.gpu.reset();
    for(auto& c:cards){
        c.gpu=std::make_unique<luma::Renderer>(c.hwnd,false,&renderer);
        c.dirty=true;
    }
}
void App::refreshAll(bool reload,int resizing){
    if(reload){backgrounds.clear();preferences();}
    for(auto& c:cards)if(c.held)c.closeGesture(false);
    // Resolve fixed anchors first, then the changed anchor and finally all
    // automatic cells. Occupancy must come from this pass, not stale HWNDs.
    for(auto& c:cards)if(state.slots[c.id].placed&&c.id!=resizing)c.place();
    if(resizing>=0&&state.slots[resizing].placed)cards[resizing].place(true);
    for(auto& c:cards)if(!state.slots[c.id].placed)c.place();
    for(auto& c:cards){
        if(!state.slots[c.id].visible || locked || c.monitor==fullscreen){
            if(c.edit)c.finishEntry(true,false);
            if(IsWindowVisible(c.hwnd))ShowWindow(c.hwnd,SW_HIDE);
        }else if(!IsWindowVisible(c.hwnd)||IsIconic(c.hwnd)){
            if(IsIconic(c.hwnd))ShowWindow(c.hwnd,SW_SHOWNOACTIVATE);
            SetWindowPos(c.hwnd,preview?HWND_TOP:HWND_BOTTOM,0,0,0,0,stackFlags|SWP_SHOWWINDOW);
        }
    }
    std::erase_if(backgrounds,[this](const auto& p){
        for(const auto& c:cards)if(c.monitor==p.first && state.slots[c.id].visible)return false;
        return true;
    });
    clock();
    weather.sync(*this);
    music.sync(*this);
}
void App::setZoom(int percent){
    percent=std::clamp(percent,minZoom,maxZoom);
    if(!awake || modal || locked || percent==state.zoom)return;
    // One commit for the group. Keep normalized positions and visibility intact.
    state.zoom=percent;
    refreshAll(false);
    save();
}
void App::setWide(Kind kind,bool wideCard){
    if(kind!=Kind::Calendar&&kind!=Kind::Tasks&&kind!=Kind::Weather)return;
    if(!awake||modal||locked||state.isWide(kind)==wideCard)return;
    const int index=int(kind);
    state.doubleWidth[index]=wideCard;
    cards[index].view.hovered=None;
    cards[index].over=false;
    refreshAll(false,index);
    save();
}
void App::restoreDesktop(){
    if(!awake||locked||modal||preview)return;
    HWND fg=GetForegroundWindow();
    wchar_t name[128]{};
    GetClassNameW(fg,name,128);
    bool shell=fg==GetShellWindow() || !wcscmp(name,L"Progman") || !wcscmp(name,L"WorkerW");
    if(!shell && !raised)return;
    if(!shell && (!wcscmp(name,L"Shell_TrayWnd") || !wcscmp(name,L"NotifyIconOverflowWindow")))return;
    DWORD pid=0;GetWindowThreadProcessId(fg,&pid);
    if(pid==GetCurrentProcessId())return;
    raised=false;
    for(auto& c:cards)if(state.slots[c.id].visible && c.monitor!=fullscreen && !c.held){
        if(IsIconic(c.hwnd))ShowWindow(c.hwnd,SW_SHOWNOACTIVATE);
        SetWindowPos(c.hwnd,HWND_BOTTOM,0,0,0,0,stackFlags|SWP_SHOWWINDOW);
        c.dirty=true;
    }
}
void App::raise(HWND below){
    if(locked||modal)return;
    HWND foregroundWindow=GetForegroundWindow();
    wchar_t activeClass[128]{};
    GetClassNameW(foregroundWindow,activeClass,128);
    raised=!preview && foregroundWindow!=GetShellWindow() &&
           wcscmp(activeClass,L"Progman")!=0 && wcscmp(activeClass,L"WorkerW")!=0;
    if(!std::any_of(state.slots.begin(),state.slots.end(),[](auto& s){return s.visible;})){
        for(auto& s:state.slots)s.visible=true;
        save();
    }
    refreshAll(false);
    // Keep the settings window interactive while previewing the group.
    for(auto& c:cards)if(state.slots[c.id].visible && c.monitor!=fullscreen)
        SetWindowPos(c.hwnd,below,0,0,0,0,stackFlags|SWP_SHOWWINDOW);
}
void App::save(){
    if(!saveState(folder,state))warn(L"无法写入小组件设置。请检查本地存储空间和目录权限。");
    notifyPreferences();
}
void App::clock(){
    KillTimer(root(),tick);
    if(locked)return;
    SYSTEMTIME time{};GetLocalTime(&time);
    bool seconds=false,minutes=false;
    for(auto& c:cards){
        if(!state.slots[c.id].visible || c.monitor==fullscreen)continue;
        auto& old=c.view.now;
        if(old.wDay!=time.wDay||old.wMonth!=time.wMonth||old.wYear!=time.wYear)c.dirty=true;
        if(c.id==0){
            seconds=!state.digital;
            minutes=true;
            if(old.wMinute!=time.wMinute||old.wHour!=time.wHour||(seconds&&old.wSecond!=time.wSecond))
                c.dirty=true;
        }else if(c.id==1)minutes=true;
        old=time;
    }
    if(minutes)SetTimer(root(),tick,UINT(1000-time.wMilliseconds+(seconds?0:(59-time.wSecond)*1000)+4),nullptr);
}
void App::report(const wchar_t* filename){
    if(!test)return;
    std::ofstream out(folder/filename);
    out<<"pid="<<GetCurrentProcessId()<<"\ntick="<<GetTickCount64()<<"\nextra_backgrounds="<<backgrounds.size()<<"\nrebuilds="<<rebuilds<<'\n';
    for(auto& [_,b]:backgrounds)out<<"wallpaper="<<(b&&b->view()!=nullptr)<<'\n';
    for(auto& c:cards)if(c.gpu)out<<"card="<<c.id<<" frames="<<c.gpu->frames<<" meshes="<<c.gpu->uploads
        <<" dpi="<<GetDpiForWindow(c.hwnd)<<" left="<<c.pos.x<<" top="<<c.pos.y<<'\n';
}
void App::mount(HWND host,const fs::path& directory,luma::Renderer& renderer,bool isolatedTest,bool proof){
    dock=host;folder=directory;test=isolatedTest;preview=proof;
    loadState(folder,state);
    WNDCLASSW wc{};
    wc.lpfnWndProc=Card::proc;wc.hInstance=GetModuleHandleW(nullptr);
    wc.lpszClassName=windowClass;wc.hIcon=LoadIconW(wc.hInstance,MAKEINTRESOURCEW(101));
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    if(!RegisterClassW(&wc))throw std::runtime_error("Card registration failed");
    for(int i=0;i<cardCount;i++){
        auto& c=cards[i]; c.app=this;c.id=i;c.view.kind=Kind(i);
        if(!CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,
            windowClass,names[i],WS_POPUP,0,0,100,100,nullptr,nullptr,wc.hInstance,&c))
            throw std::runtime_error("Card creation failed");
    }
    resetGraphics(renderer);
    awake=true;
    listener=root();
    events=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,foreground,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
    weather.start(*this);
    if(music.enableOnline&&!state.musicOnline&&!music.synthetic&&!preview){
        state.musicOnline=true;
        save();
    }
    refreshAll(true);
    if(test)SetTimer(root(),settle,1700,nullptr);
}
void App::pause(bool sleeping,HMONITOR fullscreenDisplay){
    if(!awake||(sleeping==locked && fullscreenDisplay==fullscreen))return;
    locked=sleeping;fullscreen=fullscreenDisplay;
    if(locked||fullscreen)raised=false;
    refreshAll(false);
}
DWORD App::collect(HANDLE* ready,Card** pending){
    if(!awake || locked)return 0;
    DWORD n=0;
    for(auto& c:cards)if((c.dirty||c.moving) && c.gpu && c.monitor!=fullscreen &&
                        IsWindowVisible(c.hwnd) && !IsIconic(c.hwnd)){
        ready[n]=c.gpu->ready();
        pending[n++]=&c;
    }
    return n;
}
void App::stop(){
    if(awake)report(L"widgets-end.txt");
    music.stop(*this);
    awake=false;listener=nullptr;
    if(events){UnhookWinEvent(events);events=nullptr;}
    backgrounds.clear();
    for(auto& c:cards){
        if(c.edit)c.finishEntry(false,false);
        c.gpu.reset();
        if(c.hwnd){DestroyWindow(c.hwnd);c.hwnd=nullptr;}
    }
}
App::~App(){stop();}
} // namespace widgets

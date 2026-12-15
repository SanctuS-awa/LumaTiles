#include "App.h"
#include "FixedStacks.h"
#include "../DesktopLayer.h"
#include <wtsapi32.h>
#include <commctrl.h>

#include <fstream>
#include <stdexcept>

namespace widgets {
static HWND listener;
static void CALLBACK foreground(HWINEVENTHOOK,DWORD,HWND hwnd,LONG,LONG,DWORD,DWORD){
    if(listener)PostMessageW(listener,changed,0,LPARAM(hwnd));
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
    syncStacks();
    for(auto& c:cards)c.retiring=nullptr;
    // Resolve fixed anchors first, then the changed anchor and finally all
    // automatic cells. Occupancy must come from this pass, not stale HWNDs.
    for(auto& c:cards)if(state.slot(c.index).placed&&c.index!=resizing)c.place();
    if(resizing>=0&&state.slot(resizing).placed)cards[resizing].place(true);
    for(auto& c:cards)if(!state.slot(c.index).placed)c.place();
    if(reload)resolveOverlaps(false);
    const HWND after=preview?HWND_TOP:luma::desktop::anchor();
    for(auto& c:cards){
        if(!state.slot(c.index).visible || locked || c.monitor==fullscreen){
            c.elastic.reset();
            c.depth.reset();
            c.condensation.reset();
            if(c.edit)c.finishEntry(true,false);
            if(IsWindowVisible(c.hwnd))ShowWindow(c.hwnd,SW_HIDE);
        }else if(!IsWindowVisible(c.hwnd)||IsIconic(c.hwnd)){
            if(IsIconic(c.hwnd))ShowWindow(c.hwnd,SW_SHOWNOACTIVATE);
            SetWindowPos(c.hwnd,after,0,0,0,0,stackFlags|SWP_SHOWWINDOW);
        }
    }
    std::erase_if(backgrounds,[this](const auto& p){
        for(const auto& c:cards)if(c.monitor==p.first && state.slot(c.index).visible)return false;
        return true;
    });
    clock();
    for(auto& c:cards)if(c.view.kind==Kind::Weather)c.weather.sync(*this);
    music.sync(*this);
    ambient(true);
    scheduleStacks();
}
void App::setZoom(int percent){
    percent=std::clamp(percent,minZoom,maxZoom);
    if(!awake || modal || locked || percent==state.zoom)return;
    const auto prior=state.capture(L"");
    state.zoom=percent;
    refreshAll(false);
    if(!resolveOverlaps(true)){
        state.apply(prior);
        refreshAll(false);
        warn(L"当前桌面空间不足，已保留原来的缩放比例。");
        notifyPreferences();
        return;
    }
    save();
}
void App::setWide(Kind kind,bool wideCard){
    if(!resizable(kind)||int(kind)>=int(cards.size()))return;
    if(!awake||modal||locked||state.wideAt(int(kind))==wideCard)return;
    const auto prior=state.capture(L"");
    const int index=activeCard(int(kind));
    resizeStack(index,wideCard);
    cards[index].view.hovered=None;
    cards[index].over=false;
    refreshAll(false,index);
    if(!resolveOverlaps(true)){
        state.apply(prior);
        refreshAll(false);
        warn(L"当前桌面空间不足，已保留原来的尺寸。");
        notifyPreferences();
        return;
    }
    save();
}
void App::restoreDesktop(bool settled){
    if(!awake||locked||modal||preview)return;
    const HWND fg=GetForegroundWindow();
    const HWND desktop=luma::desktop::host();
    if(!fg||!desktop){
        if(!settled)SetTimer(root(),desktopTimer,180,nullptr);
        return;
    }
    const bool shell=luma::desktop::foreground(desktop,fg);
    if(!shell&&!desktopActive&&!raised&&!settled)return;
    if(!shell&&raised){
        DWORD pid=0;GetWindowThreadProcessId(fg,&pid);
        wchar_t name[64]{};GetClassNameW(fg,name,64);
        if(pid==GetCurrentProcessId()||!wcscmp(name,L"Shell_TrayWnd")||
           !wcscmp(name,L"NotifyIconOverflowWindow"))return;
    }
    // Explorer may raise Progman just *after* the foreground notification.
    // Re-anchor on the next frame as well as at animation end. Both checks
    // are one-shot. No idle polling, keyboard hook or always-on-top window.
    if(!settled){
        if(shell)SetTimer(root(),desktopFrameTimer,16,nullptr);
        else KillTimer(root(),desktopFrameTimer);
        SetTimer(root(),desktopTimer,320,nullptr);
    }
    desktopActive=shell;
    raised=false;
    const HWND after=luma::desktop::insertAfter(desktop);
    for(auto& c:cards){
        if(!state.slot(c.index).visible||c.monitor==fullscreen||c.held||c.edit||c.keyMode)continue;
        if(IsIconic(c.hwnd))ShowWindow(c.hwnd,SW_SHOWNOACTIVATE);
        SetWindowPos(c.hwnd,after,0,0,0,0,stackFlags|SWP_SHOWWINDOW);
        c.dirty=true;
    }
    ambient(true);
    if(desktopChanged)desktopChanged(after);
}
void App::raise(HWND below){
    if(locked||modal)return;
    HWND foregroundWindow=GetForegroundWindow();
    wchar_t activeClass[128]{};
    GetClassNameW(foregroundWindow,activeClass,128);
    raised=!preview && foregroundWindow!=GetShellWindow() &&
           wcscmp(activeClass,L"Progman")!=0 && wcscmp(activeClass,L"WorkerW")!=0;
    if(!state.anyVisible()){
        for(auto& c:cards)state.slot(c.index).visible=true;
        save();
    }
    refreshAll(false);
    // Keep the settings window interactive while previewing the group.
    for(auto& c:cards)if(state.slot(c.index).visible && c.monitor!=fullscreen)
        SetWindowPos(c.hwnd,below,0,0,0,0,stackFlags|SWP_SHOWWINDOW);
}
void App::save(){
    syncStacks();
    scheduleStacks();
    if(!saveState(folder,state))warn(L"无法写入小组件设置。请检查本地存储空间和目录权限。");
    // Repaint all views of the shared list and special dates on data changes.
    for(auto& c:cards)if(c.id==1||c.id==2)c.dirty=true;
    if(editing)library.refresh();
    notifyPreferences();
}
void App::clock(){
    KillTimer(root(),tick);
    if(locked)return;
    SYSTEMTIME time{};GetLocalTime(&time);
    bool seconds=false,minutes=false;
    for(auto& c:cards){
        if(!state.slot(c.index).visible || c.monitor==fullscreen)continue;
        auto& old=c.view.now;
        if(old.wDay!=time.wDay||old.wMonth!=time.wMonth||old.wYear!=time.wYear)c.dirty=true;
        if(c.id==0){
            seconds|=!c.digital();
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
    for(auto& c:cards)if(c.gpu)out<<"card="<<c.index<<" frames="<<c.gpu->frames<<" meshes="<<c.gpu->uploads
        <<" dpi="<<GetDpiForWindow(c.hwnd)<<" left="<<c.pos.x<<" top="<<c.pos.y<<'\n';
}
void App::mount(HWND host,const fs::path& directory,luma::Renderer& renderer,bool isolatedTest,bool proof){
    weatherEpoch=GetTickCount64();
    dock=host;folder=directory;test=isolatedTest;preview=proof;
    const bool loaded=loadState(folder,state);
    bool persist=false;
    // Only the isolated optical test harness can load a free-form fixture
    // (e.g. fourteen weather surfaces in the same render comparison).
    if(!preview){
        const auto before=state.capture(L"");
        const auto layouts=state.profiles;
        useFixedStacks(state);
        std::error_code ec;
        const bool firstRun=!loaded&&!fs::exists(folder/L"widgets.dat",ec)&&!ec;
        persist=firstRun||(loaded&&(before!=state.capture(L"")||layouts!=state.profiles));
    }
    WNDCLASSW wc{};
    wc.lpfnWndProc=Card::proc;wc.hInstance=GetModuleHandleW(nullptr);
    wc.lpszClassName=windowClass;wc.hIcon=LoadIconW(wc.hInstance,MAKEINTRESOURCEW(101));
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    if(!RegisterClassW(&wc))throw std::runtime_error("Card registration failed");
    for(int i=0;i<cardCount;i++)createCard(i,Kind(i));
    for(const auto& extra:state.extras)createCard(int(cards.size()),extra.kind);
    resetGraphics(renderer);
    awake=true;
    listener=root();
    events=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,foreground,0,0,WINEVENT_OUTOFCONTEXT);
    for(auto& c:cards)if(c.id==3)c.weather.start(*this);
    if(music.enableOnline&&!state.musicOnline&&!music.synthetic&&!preview){
        state.musicOnline=true;
        persist=true;
    }
    refreshAll(true);
    if(!preview)restoreDesktop();
    if(persist)save();
    if(test)SetTimer(root(),settle,1700,nullptr);
}
void App::pause(bool sleeping,HMONITOR fullscreenDisplay){
    if(!awake||(sleeping==locked && fullscreenDisplay==fullscreen))return;
    locked=sleeping;fullscreen=fullscreenDisplay;
    if(locked||fullscreen){
        raised=false;
        if(editing)endEditing();
    }
    refreshAll(false);
}
DWORD App::collect(HANDLE* ready,Card** pending){
    if(!awake || locked)return 0;
    DWORD n=0;
    for(auto& c:cards)if((c.dirty||c.moving) && c.gpu && c.monitor!=fullscreen && state.slot(c.index).visible &&
                        IsWindowVisible(c.hwnd) && !IsIconic(c.hwnd)){
        ready[n]=c.gpu->ready();
        pending[n++]=&c;
    }
    return n;
}
void App::stop(){
    if(editing||library.hwnd)endEditing(false);
    if(awake)report(L"widgets-end.txt");
    music.stop(*this);
    if(awake){
        KillTimer(root(),ambientTimer);KillTimer(root(),smartTimer);
        KillTimer(root(),desktopTimer);KillTimer(root(),desktopFrameTimer);
    }
    telemetry.stop();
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

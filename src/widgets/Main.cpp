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
    for(auto& c:cards){
        if(auto& image=c.view.personal.photo)image->texture.reset();
        if(auto& image=c.view.personal.previous)image->texture.reset();
        c.gpu.reset();
    }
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
    if(!preview)resolveOverlaps(false);
    const HWND after=preview?HWND_TOP:luma::desktop::anchor();
    for(auto& c:cards){
        if(state.desktopHidden || !state.slot(c.index).visible || locked || c.monitor==fullscreen){
            c.elastic.reset();
            c.reveal.reset();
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
        for(const auto& c:cards)if(!state.desktopHidden&&c.monitor==p.first && state.slot(c.index).visible)return false;
        return true;
    });
    clock();
    for(auto& c:cards)if(c.view.kind==Kind::Weather)c.weather.sync(*this);
    music.sync(*this);
    personal.syncPhotos(*this);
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
    rememberLayout(prior);
    save();
}
int App::ensurePersonal(Kind kind){
    if(!personalKind(kind)||!awake||modal||locked)return -1;
    const int existing=state.indexOf(kind);
    if(existing>=0)return existing;
    if(cards.size()>=maxCards)return -1;
    const int index=int(cards.size());
    state.extras.push_back({kind,Slot{false},kind==Kind::Shelf});
    try{createCard(index,kind);}
    catch(...){
        state.extras.pop_back();
        warn(L"无法创建小组件，请稍后重试。");
        return -1;
    }
    return index;
}
void App::togglePersonal(Kind kind,HWND owner){
    const auto prior=state.capture(L"");
    const int index=ensurePersonal(kind);
    if(index>=0)toggleGroup(index,owner,&prior);
}
void App::setAccessoryPower(bool enabled){
    if(!awake||modal||locked||state.accessoryPower==enabled)return;
    state.accessoryPower=enabled;
    // A preview may use the hidden battery page. Discard its last reading
    // immediately when the user switches off peripheral information.
    if(!enabled)for(auto& card:cards){
        card.view.telemetry.accessories.clear();
        if(card.previousPage)for(auto& layer:card.previousPage->leaving)
            layer.view.telemetry.accessories.clear();
        if(card.view.kind==Kind::Battery)card.dirty=true;
    }
    nextSample=0;
    ambient(true);
    save();
}
void App::setWide(Kind kind,bool wideCard){
    if(!resizable(kind)||!awake||modal||locked||state.isWide(kind)==wideCard)return;
    const int slotId=personalKind(kind)?ensurePersonal(kind):state.indexOf(kind);
    if(slotId<0||slotId>=int(cards.size()))return;
    const auto prior=state.capture(L"");
    const int index=activeCard(slotId);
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
    rememberLayout(prior);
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
        if(state.desktopHidden||!state.slot(c.index).visible||c.monitor==fullscreen||c.held||c.edit||c.keyMode)continue;
        if(IsIconic(c.hwnd))ShowWindow(c.hwnd,SW_SHOWNOACTIVATE);
        SetWindowPos(c.hwnd,after,0,0,0,0,stackFlags|SWP_SHOWWINDOW);
        c.dirty=true;
    }
    ambient(true);
    if(desktopChanged)desktopChanged(after);
}
void App::setDesktopHidden(bool hidden){
    if(!awake||locked||modal||state.desktopHidden==hidden)return;
    if(hidden)raised=false;
    state.desktopHidden=hidden;
    refreshAll(false);
    if(!hidden)for(auto& c:cards)c.appear();
    save();
}
void App::raise(HWND below){
    if(locked||modal||!state.anyVisible())return;
    if(state.desktopHidden)setDesktopHidden(false);
    HWND foregroundWindow=GetForegroundWindow();
    wchar_t activeClass[128]{};
    GetClassNameW(foregroundWindow,activeClass,128);
    raised=!preview && foregroundWindow!=GetShellWindow() &&
           wcscmp(activeClass,L"Progman")!=0 && wcscmp(activeClass,L"WorkerW")!=0;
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
namespace {
uint64_t utcMillis(){
    return uint64_t(duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count());
}
void loadTimer(const fs::path& folder,Countdown& countdown){
    Countdown::Record record{};
    std::ifstream file(folder/L"countdown.dat",std::ios::binary);
    if(file.read(reinterpret_cast<char*>(record.data()),sizeof record)&&file.peek()==EOF)
        countdown.restore(record,GetTickCount64(),utcMillis());
}
bool storeTimer(const fs::path& folder,const Countdown& countdown){
    if(folder.empty())return false;
    std::error_code ec;
    fs::create_directories(folder,ec);
    if(ec)return false;
    const auto path=folder/L"countdown.dat";
    const auto tmp=folder/(L"countdown."+std::to_wstring(GetCurrentProcessId())+L"."+
                            std::to_wstring(GetTickCount64())+L".tmp");
    const auto record=countdown.snapshot(GetTickCount64(),utcMillis());
    HANDLE file=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;
    DWORD written=0;
    const bool ok=WriteFile(file,record.data(),DWORD(sizeof record),&written,nullptr)&&
                  written==sizeof record&&FlushFileBuffers(file);
    CloseHandle(file);
    if(ok&&MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))return true;
    DeleteFileW(tmp.c_str());
    return false;
}
}
void App::saveCountdown(){
    if(!storeTimer(folder,countdown)&&warn)warn(L"倒计时状态无法保存，重新启动后可能无法恢复。");
}
void App::countdownAction(int action,int draft){
    if(!awake||locked||modal||editing||state.desktopHidden)return;
    const auto now=GetTickCount64();
    const auto face=countdown.face(now);
    if(face.phase==TimerPhase::Running&&!face.seconds){clock();return;}
    if(draft>=0){
        if(!countdown.configure(draft))return;
    }else if(action==TimerToggle)countdown.toggle(now);
    else if(action==TimerReset)countdown.reset();
    else return;
    saveCountdown();
    clock();
}
void App::clock(){
    KillTimer(root(),tick);
    if(locked)return;
    const auto now=GetTickCount64();
    if(countdown.expire(now)){
        saveCountdown();
        if(test)SetPropW(root(),L"CountdownFinished",HANDLE(INT_PTR(1)));
        else if(timerFinished)timerFinished();
    }
    SYSTEMTIME time{};GetLocalTime(&time);
    bool seconds=false,minutes=false,timerVisible=false;
    for(auto& c:cards){
        if(c.id==0)c.view.countdown=state.countdownAt(c.index);
        if(state.desktopHidden||!state.slot(c.index).visible||c.monitor==fullscreen)continue;
        if(c.view.countdown){
            timerVisible=true;
            const auto next=countdown.face(now);
            c.dirty|=c.view.timer!=next;
            c.view.timer=next;
            if(test){
                SetPropW(c.hwnd,L"CountdownSeconds",HANDLE(INT_PTR(1+next.seconds)));
                SetPropW(c.hwnd,L"CountdownPhase",HANDLE(INT_PTR(next.phase)));
                if(next.phase!=TimerPhase::Done)RemovePropW(root(),L"CountdownFinished");
            }
            continue;
        }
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
    int wait=countdown.wakeIn(now,timerVisible);
    if(minutes){
        const int next=1000-time.wMilliseconds+(seconds?0:(59-time.wSecond)*1000)+4;
        if(!wait||next<wait)wait=next;
    }
    if(wait)SetTimer(root(),tick,UINT(wait),nullptr);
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
    personal.load(*this);
    bool persist=false;
    // Only the isolated optical test harness can load a free-form fixture
    // (e.g. fourteen weather surfaces in the same render comparison).
    if(!preview){
        loadTimer(folder,countdown);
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
    for(auto& c:cards)if(!state.desktopHidden&&(c.dirty||c.moving) && c.gpu && c.monitor!=fullscreen && state.slot(c.index).visible &&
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
    personal.stop(*this);
    if(awake){
        // Rebase on current UTC after a wall-clock change during this session.
        if(!preview&&countdown.face(GetTickCount64()).phase==TimerPhase::Running)
            storeTimer(folder,countdown);
        KillTimer(root(),ambientTimer);KillTimer(root(),smartTimer);
        KillTimer(root(),desktopTimer);KillTimer(root(),desktopFrameTimer);
    }
    telemetry.stop();
    awake=false;listener=nullptr;
    if(events){UnhookWinEvent(events);events=nullptr;}
    backgrounds.clear();
    for(auto& c:cards){
        if(c.edit)c.finishEntry(c.view.kind==Kind::Note,false);
        releasePersonal(c);
        c.gpu.reset();
        if(c.hwnd){DestroyWindow(c.hwnd);c.hwnd=nullptr;}
    }
}
App::~App(){stop();}
} // namespace widgets

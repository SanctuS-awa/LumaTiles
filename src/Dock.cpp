#include "Dock.h"
#include "DesktopLayer.h"
#include <windowsx.h>
#include <shellscalingapi.h>
#include <wtsapi32.h>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace dock {
namespace fs=std::filesystem;
using Surface=luma::edge::Surface;

static HMONITOR resolveMonitor(const std::wstring& device){
    struct Request { const std::wstring& device; HMONITOR found{}; } request{device};
    if(!device.empty())EnumDisplayMonitors(nullptr,nullptr,[](HMONITOR m,HDC,LPRECT,LPARAM arg)->BOOL{
        auto& req=*reinterpret_cast<Request*>(arg);
        MONITORINFOEXW info{};info.cbSize=sizeof(info);
        if(GetMonitorInfoW(m,&info) && info.szDevice==req.device){req.found=m;return FALSE;}
        return TRUE;
    },LPARAM(&request));
    return request.found?request.found:MonitorFromPoint({},MONITOR_DEFAULTTOPRIMARY);
}
void App::preferences(){
    const bool wasOpaque=opaque,wasContrast=contrast,wasReduced=reduced;
    BOOL animation=TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animation,0);
    reduced=!animation;
    HIGHCONTRASTW hc{sizeof(hc)};
    contrast=SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(hc),&hc,0) && (hc.dwFlags&HCF_HIGHCONTRASTON);
    DWORD transparent=1,bytes=sizeof(transparent);
    RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"EnableTransparency",RRF_RT_REG_DWORD,nullptr,&transparent,&bytes);
    opaque=contrast || !transparent;
    if(wasOpaque!=opaque||wasContrast!=contrast||wasReduced!=reduced)dirty=true;
}
void App::measure(HMONITOR m){
    display.cbSize=sizeof(display);
    if(!GetMonitorInfoW(m,&display))return;
    if(monitor!=m){monitor=m;wallpaperDirty=true;if(active)wallpaperModeChanged();}
    UINT x=96,y=96;
    GetDpiForMonitor(m,MDT_EFFECTIVE_DPI,&x,&y);
    Surface area{};
    if(luma::edge::querySurface(m,{},x,area,true))display.rcWork=area.work;
    layout.measure(display.rcWork,x,count(),config.size,config.iconScale);
    pose.x=layout.midX();pose.y=layout.midY();pose.scale=layout.scale;
}
void App::moveWindow(POINT p){
    SetWindowPos(window,nullptr,p.x,p.y,layout.width,layout.height,flags);
    dirty=true;
}
void App::place(bool home){
    measure(resolveMonitor(config.monitor));
    auto p=layout.position(config.x,config.y);
    // The temporary position is derived from the stored anchor, never persisted.
    if(layer&&!home&&!manual){
        switch(side){
        case Surface::Top: p.y=layout.range.top; break;
        case Surface::Left: p.x=layout.range.left; break;
        case Surface::Right: p.x=layout.range.right; break;
        default:p.y=layout.range.bottom;
        }
    }
    moveWindow(p);
}
void App::rebuild(bool warp){
    background.stop();
    visual.reset();
    gpu.reset();
    gpu=std::make_unique<luma::Renderer>(window,warp);
    panel.resetGraphics();
    visual=std::make_unique<DockVisual>();
    if(desk.awake)desk.resetGraphics(*gpu);
    if(active)wallpaperModeChanged();
    wallpaperDirty=true;
    if(active)icons(); // arranged() supplies the initial icons.
    dirty=true;
}
void App::recoverGraphics(bool warp){
    KillTimer(window,recover);
    if(power.paused())return;
    ++resets;
    try{rebuild(warp);}
    catch(...){
        // The graphics adapter may still be coming online after resume.
        // Keep the UI message loop alive while waiting for a usable device.
        visual.reset();
        gpu.reset();
        SetTimer(window,recover,warp?5000:1100,nullptr);
    }
}
void App::icons(){
    if(!visual)return;
    std::vector<HICON> handles;
    for(const auto& path:config.paths){
        auto it=artwork.find(path);
        handles.push_back(it==artwork.end()?nullptr:it->second.image.get());
    }
    visual->setIcons(handles);
    dirty=true;
}
void App::arranged(){
    std::erase_if(artwork,[&](const auto& pair){
        return std::find(config.paths.begin(),config.paths.end(),pair.first)==config.paths.end();
    });
    std::deque<std::wstring> pending;
    for(const auto& path:config.paths)if(!artwork.contains(path))pending.push_back(path);
    work.fetch(std::move(pending));
    icons();
    focus=std::clamp(focus,0,std::max(0,count()-1));
    hot=-1;hover=false;hideTip();
    place();
    NotifyWinEvent(EVENT_OBJECT_REORDER,window,OBJID_CLIENT,CHILDID_SELF);
}
void App::changed(){
    desk.libraryTheme=config.theme;desk.libraryAccent=config.accent;
    if(desk.editing)desk.library.refresh();
    ++revision;
    work.write(config);
    panel.sync();
    dirty=true;
}
void App::selectMaterial(int index){
    if(index<0 || index>2)return;
    setGlassPercent(luma::glassAnchor(index),true);
}
void App::setGlassPercent(int percent,bool commit){
    percent=std::clamp(percent,0,100);
    // Desk references this same Settings instance. Preview never mutates
    // the saved Config, even if an unrelated setting is committed mid-drag.
    if(settings.glassPercent()!=percent){
        settings.applyGlassPercent(percent);
        dirty=true;
        for(auto& card:desk.cards)card.dirty=true;
    }
    if(commit){
        config.setGlassPercent(percent);
        changed();
    }
}

// Keep fullscreen detection for the widgets, without listening for mouse
// input while the user has explicitly hidden the Dock.
void App::syncEdge(){edge.setBusy(config.hidden||power.paused()||busy());}
bool App::ensureEdge(){
    if(!edge.online()&&!edge.start(window,border,true)){
        SetTimer(window,retryEdge,5000,nullptr);
        return false;
    }
    KillTimer(window,retryEdge);
    syncEdge();
    return true;
}
void App::setHidden(bool hidden){
    if(hidden!=config.hidden){
        cancel();
        KillTimer(window,dismiss);
        config.hidden=hidden;
        changed();
        policy();
    }
    if(!hidden)reveal();
}
void App::lower(){
    layer=manual=false;
    pose.motion.lift={};
    const bool hide=blocked()||config.hidden;
    SetWindowPos(window,luma::desktop::anchor(),0,0,0,0,stack|(hide?SWP_HIDEWINDOW:0));
    place(true);
}
void App::policy(){
    if(policyBusy)return;
    policyBusy=true;
    syncEdge();
    const bool enteringFull=!full&&edge.fullscreen();
    full=edge.fullscreen();
    desk.pause(power.paused(),full?monitor:nullptr);
    if(blocked()||config.hidden){
        if(modal&&(power.paused()||enteringFull))EndMenu();
        if(gesture||keys||hover||insert>=0)cancel();
        raised=animating=false;
        if(layer)lower();
        if(IsWindowVisible(window))ShowWindow(window,SW_HIDE);
    }else{
        if(edge.raised()!=raised){
            raised=edge.raised();
            if(raised&&!layer){
                side=edge.side();
                layer=true;
                place();
                SetWindowPos(window,HWND_TOPMOST,0,0,0,0,stack|SWP_SHOWWINDOW);
            }
            dirty=true;
        }
        if(!IsWindowVisible(window)){
            SetWindowPos(window,layer?HWND_TOPMOST:luma::desktop::anchor(),0,0,0,0,stack|SWP_SHOWWINDOW);
            dirty=true;
        }
        if(edge.fullyCovered()&&!layer&&hover&&!gesture){
            hover=false;hot=-1;hideTip();dirty=true;
        }
    }
    policyBusy=false;
}
void App::reveal(){
    if(blocked()||config.hidden)return;
    if(IsIconic(window))ShowWindow(window,SW_SHOWNOACTIVATE);
    if(!ensureEdge()){
        // Explicit user request with an unavailable event service.
        layer=raised=dirty=true;
        SetWindowPos(window,HWND_TOPMOST,0,0,0,0,stack|SWP_SHOWWINDOW);
        SetTimer(window,dismiss,3500,nullptr);
        return;
    }
    edge.reveal();
    policy();
}

void App::queueWallpaper(UINT delay){
    if(power.paused())return;
    // Collapse repeated shell broadcasts during a transition.
    const auto now=GetTickCount64();
    if(!firstSignal)firstSignal=now;
    auto due=std::min(now+delay,firstSignal+2500);
    if(lastRead)due=std::max(due,lastRead+2500);
    SetTimer(window,reloadSource,due>now?UINT(due-now):USER_TIMER_MINIMUM,nullptr);
}
void App::refreshWallpaper(bool manualRequest){
    KillTimer(window,reloadSource);
    firstSignal=0;
    auto hadLayer=sources.layer(monitor);
    sources.poll();
    if(hadLayer!=sources.layer(monitor))panel.sync();
    wallpaperModeChanged();
    wallpaperDirty=dirty=true;
    panel.refreshPreview();
    // Even a fully covered Dock must wake its visible cards. Do not
    // reposition the cards, interrupt a gesture or restart their timers.
    desk.backgrounds.clear();
    for(auto& c:desk.cards)c.dirty=true;
    if(manualRequest && !blocked()){
        retried=false;
        syncWallpaper(true);
    }
}
void App::syncWallpaper(bool manualRequest){
    if(!wallpaperDirty || !gpu)return;
    wallpaperDirty=false;
    if(opaque){background.stop();return;}
    wallpaperHost=luma::Backdrop::wallpaperWindow(monitor);
    // Dynamic reads belong to the worker, including after scene changes.
    // During startup the fallback is visible until its first valid frame.
    if(!manualRequest && config.wallpaperMode!=2 && wallpaperHost &&
       sources.layer(monitor)==wallpaperHost){
        if(background.view() && !background.fromLayer(wallpaperHost))background.stop();
        lastRead=GetTickCount64();
        return;
    }
    ++reads;
    lastRead=GetTickCount64();
    if(background.wallpaper(gpu->device(),monitor,true)){
        if(background.lastUpload())++loads;
        retried=false;
    }else if(!retried){
        // WPE may be rebuilding its child window or showing a black frame.
        // Keep the fallback until one bounded retry completes.
        retried=true;
        queueWallpaper(1800);
    }
}
void App::paint(){
    dirty=false;
    auto now=Clock::now();
    const float dt=std::clamp(std::chrono::duration<float>(now-previous).count(),.0001f,animating?.05f:.008f);
    previous=now;
    animating=pose.motion.tick(dt,settings.response,bool(gesture),hover||gesture||insert>=0,raised,reduced);
    if(layer&&!raised && !busy() && pose.motion.lift.x==0)lower();
    const float lift=pose.motion.lift.x;
    pose.x=layout.midX();
    pose.y=layout.midY();
    if(side==Surface::Top||side==Surface::Bottom)
        pose.y+=(side==Surface::Top?1:-1)*6*layout.dpi*lift;
    gpu->resize(layout.width,layout.height);
    if(!layer)syncWallpaper();
    auto* source=(opaque||layer||wallpaperDirty)?nullptr:background.view();
    POINT origin{};ClientToScreen(window,&origin);
    RECT bounds=background.bounds();OffsetRect(&bounds,-origin.x,-origin.y);
    const auto frame=pose.snapshot(settings,layout.width,layout.height,bounds,true,!source,layout.glass);
    gpu->draw(frame,layout.glass,source);

    Overlay o;
    const float s=layout.scale;
    o.scale=s;o.highContrast=contrast;
    o.showEmpty=count()==0;
    if(insert>=0)o.insertX=count()?layout.slot(insert)-.5f*layout.pitch():layout.slot(0);
    const bool sort=gesture.phase==Gesture::Sorting;
    const int target=sort||insert>=0?-1:gesture?gesture.source:hot;
    const bool onGear=target==layout.gearIndex();
    animating|=gear.zoom.step(onGear?1.f:0.f,dt,39,reduced);
    animating|=gear.press.step(onGear&&gesture.phase==Gesture::Pressed?1.f:0.f,dt,52,reduced);
    o.gear={layout.gearX(),pose.y,s*(36+3*gear.zoom.x-5*gear.press.x),keys&&focus==layout.gearIndex()};
    o.gearLight=gear.zoom.x;
    const float addOver=std::max(0.f,pose.motion.light.x-gear.zoom.x);
    const float addPress=std::max(0.f,pose.motion.force.x-gear.press.x);
    o.empty={layout.slot(0),pose.y,s*(40+4*addOver-8*addPress),keys&&focus==0};
    const int selected=onGear?-1:target;
    o.front=sort?gesture.source:selected;
    POINT pt=gesture.last;ScreenToClient(window,&pt);
    for(int i=0;i<count();i++){
        auto& a=entries[i];
        const int distance=selected<0?10:std::abs(selected-i);
        animating|=a.zoom.step(distance==0?1.f:distance==1?.34f:0.f,dt,39,reduced);
        animating|=a.press.step(gesture && !sort && i==gesture.source?1.f:0.f,dt,52,reduced);
        float dest=float(i);
        if(sort)dest=float(previewSlot(i,gesture.source,gesture.dest));
        if(insert>=0)dest+=i<insert?-.085f:.085f;
        if(sort&&i==gesture.source){
            a.x={std::clamp((pt.x-gesture.dx-layout.slot(0))/layout.pitch(),-.15f,count()-.85f),0};
        }else animating|=a.x.step(dest,dt,40,reduced);
        float y=pose.y+(2*a.press.x-3*a.zoom.x)*s;
        float size=40+6*a.zoom.x-7*a.press.x;
        if(sort&&i==gesture.source){ y+=std::clamp(pt.y-pose.y-gesture.dy,-11*s,11*s);size=45; }
        o.icons.push_back({layout.slot(0)+a.x.x*layout.pitch(),y,s*size,keys&&i==focus});
    }
    visual->draw(*gpu,o);
    gpu->present();
    if(desk.test){
        SetPropW(window,L"GlassPreset",HANDLE(INT_PTR(settings.preset+1)));
        SetPropW(window,L"GlassPercent",HANDLE(INT_PTR(settings.glassPercent()+1)));
    }
    if(stats&&!dirty&&!animating)SetTimer(window,102,1200,nullptr);
}
void App::writeStats(const wchar_t* name){
    if(!stats||!gpu)return;
    std::ofstream f(fs::path(folder)/name);
    const auto band=edge.trigger();
    char adapter[512]{};
    WideCharToMultiByte(CP_UTF8,0,gpu->adapter().c_str(),-1,adapter,sizeof(adapter),nullptr,nullptr);
    f<<"pid="<<GetCurrentProcessId()<<"\nticks="<<GetTickCount64()<<"\nframes="<<gpu->frames
     <<"\nmesh_uploads="<<gpu->uploads<<"\nwallpaper_uploads="<<loads<<"\nwallpaper_reads="<<reads
     <<"\nwallpaper="<<(background.view()!=nullptr)<<"\nwallpaper_layer="<<(wallpaperHost!=nullptr)
     <<"\nengine_metadata="<<sources.engineTracked()<<"\ncovered="<<edge.covered()
     <<"\nwallpaper_mode="<<config.wallpaperMode<<"\nmotion_samples="<<samples
     <<"\nmotion_updates="<<uploads<<"\nmotion_failures="<<misses<<"\nmotion_pauses="<<pauses
     <<"\nmotion_worker_ms="<<readTime<<"\nmotion_region_pixels="<<uploadPixels
     <<"\nfully_covered="<<edge.fullyCovered()<<"\ntemporary="<<layer<<"\nfullscreen="<<full
     <<"\nhidden="<<config.hidden<<"\ndock_visible="<<(IsWindowVisible(window)!=FALSE)
     <<"\nedge_listening="<<edge.listening()
     <<"\ntrigger="<<band.left<<','<<band.top<<','<<band.right<<','<<band.bottom
     <<"\nlocal_bytes="<<gpu->videoBytes(DXGI_MEMORY_SEGMENT_GROUP_LOCAL)
     <<"\nsettings_glass_frames="<<panel.glassFrames()
     <<"\ndevice_resets="<<resets<<"\npins="<<count()<<"\ndpi="<<GetDpiForWindow(window)
     <<"\nadapter="<<adapter<<'\n';
}
void App::loop(){
    unsigned failures=0;
    while(!closing){
        MSG msg{};
        for(int n=0;n<96 && !closing && PeekMessageW(&msg,nullptr,0,0,PM_REMOVE);n++){
            if(msg.message==WM_QUIT){closing=true;break;}
            if(panel.translate(msg))continue;
            TranslateMessage(&msg);DispatchMessageW(&msg);
        }
        if(closing)break;
        if(!desk.editorChanges.empty()){
            desk.flushEditorChanges();
            continue;
        }
        const bool draw=gpu && (dirty||animating) && !config.hidden && !blocked() && IsWindowVisible(window) && !IsIconic(window) &&
                         (!edge.fullyCovered()||layer||gesture||gpu->frames==0);
        HANDLE signals[1+widgets::maxCards]{};
        widgets::Card* pending[1+widgets::maxCards]{};
        DWORD n=0;
        if(draw)signals[n++]=gpu->ready();
        if(gpu)n+=desk.collect(signals+n,pending+n);
        DWORD result=MsgWaitForMultipleObjectsEx(n,signals,n?3000:INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if(result==n)continue;
        try{
            if(result==WAIT_FAILED)throw std::runtime_error("DXGI wait failed");
            if(result==WAIT_TIMEOUT || result>=n)throw std::runtime_error("DXGI timeout");
            // Consume each swap chain's frame token once. A busy Dock must not
            // starve a clock tick, and an idle calendar needs no backbuffer.
            for(DWORD k=0;k<n;k++)if(k==result||WaitForSingleObject(signals[k],0)==WAIT_OBJECT_0){
                if(pending[k]){
                    pending[k]->draw();
                    panel.cardPresented(pending[k]->index);
                }else paint();
            }
            failures=0;
        }catch(...){
            if(++failures>2){
                // Repeated loss during display re-enumeration must not turn
                // into a tight device recreation loop or terminate the app.
                visual.reset();
                gpu.reset();
                SetTimer(window,recover,5000,nullptr);
                failures=0;
            }else recoverGraphics(failures>1);
        }
    }
    writeStats(L"end.txt");
}

int App::run(){
    int argc=0;
    auto args=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(args&&argc==2&&!wcscmp(args[1],L"--remove-startup")){
        LocalFree(args);
        return startup::setEnabled(false)?0:1;
    }
    folder=dataFolder();
    bool widgetTest=false,widgetPreview=false,openPanel=false,loginStart=false,musicTest=false,musicLive=false,quitExisting=false;
    for(int i=1;i<argc;i++){
        std::wstring arg=args[i];
        if(arg.starts_with(L"--data-dir=")){folder=arg.substr(11);isolated=true;}
        else if(arg==L"--data-dir"&&i+1<argc){folder=args[++i];isolated=true;}
        else if(arg==L"--stats")stats=true;
        else if(arg==L"--settings")openPanel=true;
        else if(arg==L"--startup")loginStart=true;
        else if(arg==L"--quit")quitExisting=true;
        else if(arg==L"--test")widgetTest=true;
        else if(arg==L"--preview")widgetPreview=true;
        else if(arg==L"--music-test")musicTest=true;
        else if(arg==L"--music-live")musicLive=true;
        else if(arg==L"--enable-online-lyrics")desk.music.enableOnline=true;
        else if(arg==L"--defer-weather")desk.weather.deferRefresh=true;
    }
    LocalFree(args);
    if(folder.empty())throw std::runtime_error("Cannot determine LumaTiles data directory");
    folder=fs::absolute(folder).lexically_normal().wstring();
    stats=stats&&isolated;
    if(stats)fs::create_directories(folder);
    std::wstring key=folder;
    CharLowerBuffW(key.data(),DWORD(key.size()));
    // The legacy mutex and host class also find an already-running 0.2.x.
    identity=L"LumaDock."+std::to_wstring(std::hash<std::wstring>{}(key));
    singleton=CreateMutexW(nullptr,FALSE,(L"Local\\"+identity).c_str());
    if(singleton && GetLastError()==ERROR_ALREADY_EXISTS){
        HWND existing{};
        while((existing=FindWindowExW(nullptr,existing,L"LumaDock.Window",nullptr))!=nullptr)
            if(GetPropW(existing,identity.c_str())){
                if(quitExisting){
                    if(!IsWindowEnabled(existing))return 2;
                    return PostMessageW(existing,WM_CLOSE,0,0)?0:2;
                }
                if(loginStart)return 0;
                DWORD pid{};
                if(GetWindowThreadProcessId(existing,&pid)&&pid)AllowSetForegroundWindow(pid);
                PostMessageW(existing,wake,openPanel,0);
                break;
            }
        return 0;
    }
    if(quitExisting)return 0;
    load(folder,config);
    if(config.paths.size()>MaxPins)config.paths.resize(MaxPins);
    settings.applyGlassPercent(config.glassPercent());
    entries.resize(count());
    for(int i=0;i<count();i++)entries[i].x.x=float(i);
    preferences();
    WNDCLASSW wc{};
    wc.lpfnWndProc=proc;wc.hInstance=instance;
    wc.lpszClassName=L"LumaDock.Window";wc.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(101));
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    if(!RegisterClassW(&wc))throw std::runtime_error("Cannot register LumaTiles");
    window=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,
        wc.lpszClassName,L"LumaTiles",WS_POPUP,0,0,120,100,nullptr,nullptr,instance,this);
    if(!window)throw std::runtime_error("Cannot create LumaTiles");
    SetPropW(window,identity.c_str(),HANDLE(1));
    rebuild(false);
    work.start(window,folder);
    arranged();
    oleDrop=registerDrop(window,[this](Paths paths,POINT screen){
        ScreenToClient(window,&screen);
        if(!blocked()&&layout.inside(screen,pose))add(std::move(paths),layout.insertion(float(screen.x)));
    },[this](POINT p,bool validDrop){
        ScreenToClient(window,&p);
        int next=validDrop&&!blocked()&&layout.inside(p,pose)?layout.insertion(float(p.x)):-1;
        if(insert!=next){insert=next;syncEdge();dirty=true;hideTip();}
    });
    if(!oleDrop)DragAcceptFiles(window,TRUE);
    if(loginStart&&!FindWindowW(L"Shell_TrayWnd",nullptr))SetTimer(window,retryTray,800,nullptr);
    else trayIcon();
    SetWindowPos(window,luma::desktop::anchor(),0,0,0,0,stack|(config.hidden?0:SWP_SHOWWINDOW));
    if(!ensureEdge())notify(L"边缘唤出暂不可用，正在重试。可从通知区域显示程序坞。");
    active=true;
    WTSRegisterSessionNotification(window,NOTIFY_FOR_THIS_SESSION);
    displayNotice=RegisterPowerSettingNotification(window,&GUID_SESSION_DISPLAY_STATUS,DEVICE_NOTIFY_WINDOW_HANDLE);
    sourceNotice=RegisterPowerSettingNotification(window,&GUID_ACDC_POWER_SOURCE,DEVICE_NOTIFY_WINDOW_HANDLE);
    sources.poll();
    SetTimer(window,checkSource,2000,nullptr);
    desk.sharedWallpaper=[this](HMONITOR m)->luma::Backdrop*{
        if(m!=monitor)return nullptr;
        syncWallpaper();return &background;
    };
    desk.warn=[this](const wchar_t* text){notify(text);};
    desk.timerFinished=[this]{notify(L"倒计时结束，时间到了。",true);};
    desk.libraryTheme=config.theme;desk.libraryAccent=config.accent;
    desk.preferencesChanged=[this]{panel.sync();};
    desk.leaveEditor=[this]{panel.leaveLibrary();};
    desk.desktopChanged=[this](HWND after){
        if(blocked())return;
        if(!config.hidden&&!layer&&!busy()){
            if(IsIconic(window))ShowWindow(window,SW_SHOWNOACTIVATE);
            SetWindowPos(window,after,0,0,0,0,stack|SWP_SHOWWINDOW);
            dirty=true;
        }
        nextVisibility=0;
        if(config.wallpaperMode!=2&&sources.hasLayer())SetTimer(window,sampleLayer,50,nullptr);
    };
    try{
        desk.music.synthetic=isolated&&widgetTest&&musicTest;
        desk.music.liveTest=isolated&&widgetTest&&musicLive&&!musicTest;
        desk.mount(window,folder,*gpu,isolated&&widgetTest,isolated&&widgetTest&&widgetPreview);
    }catch(...){
        desk.stop();
        notify(L"桌面小组件未能启动，程序坞仍可正常使用。");
    }
    policy();
    wallpaperModeChanged();
    if(!isolated&&!config.hidden&&!loginStart)reveal();
    // Only an actual legacy login can migrate an existing opt-in. Defer COM
    // until the first frames have been submitted. No scheduler call thereafter.
    migrationPending=loginStart&&!isolated&&startup::hasLegacyEntry();
    if(migrationPending)
        SetTimer(window,migrateStartup,2000,nullptr);
    if(openPanel)showSettings();
    if(stats){SetTimer(window,100,3000,nullptr);SetTimer(window,101,10000,nullptr);}
    loop();
    return 0;
}
App::~App(){
    active=false;
    feed.stop();
    panel.close();
    desk.stop();
    work.stop();
    edge.stop();background.stop();
    if(window){
        if(oleDrop)RevokeDragDrop(window);
        WTSUnRegisterSessionNotification(window);
        if(displayNotice)UnregisterPowerSettingNotification(displayNotice);
        if(sourceNotice)UnregisterPowerSettingNotification(sourceNotice);
        Shell_NotifyIconW(NIM_DELETE,&tray);
        RemovePropW(window,identity.c_str());
        visual.reset();gpu.reset();
        DestroyWindow(window);
    }
    if(singleton)CloseHandle(singleton);
}
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if(FAILED(OleInitialize(nullptr)))return 1;
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_WIN95_CLASSES};
    InitCommonControlsEx(&controls);
    int result=1;
    try{dock::App app;result=app.run();}
    catch(const std::exception& e){MessageBoxA(nullptr,e.what(),"LumaTiles",MB_ICONERROR);}
    OleUninitialize();
    return result;
}

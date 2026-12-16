#include "Dock.h"
#include "DockAccessible.h"
#include <windowsx.h>
#include <wtsapi32.h>

namespace dock {
int App::hit(POINT p) const {
    if(!count()||layout.overGear(p,pose))return layout.target(p,pose);
    if(!layout.inside(p,pose)||std::abs(p.y-pose.y)>26*layout.scale)return -1;
    // While a reorder settles the displayed centres may still be in transit.
    int result=-1;
    float best=26*layout.scale;
    for(int i=0;i<count();++i){
        const float distance=std::abs(p.x-layout.slot(0)-entries[i].x.x*layout.pitch());
        if(distance<=best){best=distance;result=i;}
    }
    return result;
}
void App::begin(POINT p){
    if(blocked()||modal||gesture||!IsWindowVisible(window)||!layout.inside(p,pose))return;
    if(keys)keyboard(false);
    hideTip();
    gesture={};gesture.phase=Gesture::Pressed;
    gesture.foreground=GetForegroundWindow();
    gesture.physical=(GetAsyncKeyState(VK_LBUTTON)&0x8000)!=0;
    hot=gesture.source=gesture.dest=hit(p);
    hover=true;
    pose.dx=p.x-pose.x;pose.dy=p.y-pose.y;
    gesture.dx=hot>=0 && hot<count()?p.x-layout.slot(hot):pose.dx;
    gesture.dy=pose.dy;
    ClientToScreen(window,&p);gesture.down=gesture.last=p;
    syncEdge();
    SetCapture(window);
    SetTimer(window,watch,16,nullptr);
    dirty=true;
}
void App::move(POINT p){
    if(blocked()||modal||!IsWindowVisible(window))return;
    if(!gesture){
        const bool inside=layout.inside(p,pose);
        const int i=hit(p);
        if(hot!=i){hideTip();if(i>=0&&(count()||i==layout.gearIndex()))SetTimer(window,hint,520,nullptr);}
        if(inside){
            TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,window,0};
            TrackMouseEvent(&track);
        }
        if(hover!=inside||hot!=i){hover=inside;hot=i;dirty=true;}
        return;
    }
    POINT point=p;ClientToScreen(window,&point);
    gesture.last=point;
    auto& phase=gesture.phase;
    if(phase==Gesture::Pressed){
        auto dpi=GetDpiForWindow(window);
        if(std::abs(point.x-gesture.down.x)<GetSystemMetricsForDpi(SM_CXDRAG,dpi) &&
           std::abs(point.y-gesture.down.y)<GetSystemMetricsForDpi(SM_CYDRAG,dpi))return;
        phase=gesture.source<0||gesture.source>=count()?Gesture::Moving:Gesture::Sorting;
    }
    if(phase==Gesture::Moving){
        auto screen=MonitorFromPoint(point,MONITOR_DEFAULTTONEAREST);
        if(screen!=monitor){
            const float old=layout.scale;
            measure(screen);
            gesture.dx*=layout.scale/old;gesture.dy*=layout.scale/old;
            gesture.horizontal={};gesture.vertical={};
        }
        auto& r=layout.range;
        LONG x=gesture.horizontal.adjust(std::lround(point.x-layout.midX()-gesture.dx),r.left,r.right,layout.dpi,true);
        LONG y=gesture.vertical.adjust(std::lround(point.y-pose.y-gesture.dy),r.top,r.bottom,layout.dpi,false);
        moveWindow({x,y});
        p={point.x-x,point.y-y};
    }else{
        gesture.dest=layout.inside(p,pose)?layout.nearest(p.x-gesture.dx):gesture.source;
    }
    pose.dx=std::clamp(p.x-pose.x,-layout.glass.width*layout.scale*.5f,layout.glass.width*layout.scale*.5f);
    pose.dy=std::clamp(p.y-pose.y,-32*layout.scale,32*layout.scale);
    dirty=true;
}
void App::finish(bool undo){
    if(!gesture)return;
    const auto g=gesture;
    gesture={};
    KillTimer(window,watch);
    if(GetCapture()==window)ReleaseCapture();
    POINT p=g.last;ScreenToClient(window,&p);
    const bool accept=!undo&&!blocked()&&layout.inside(p,pose);
    const int target=hit(p);
    bool click=false;
    if(g.phase==Gesture::Moving){
        if(undo)place();
        else{
            POINT pos{};ClientToScreen(window,&pos);
            const auto& r=layout.range;
            config.x=Snap::fraction(pos.x,r.left,r.right,.5);
            config.y=Snap::fraction(pos.y,r.top,r.bottom,1);
            config.monitor=display.szDevice;
            manual=layer;
            changed();
        }
    }else if(g.phase==Gesture::Sorting){
        if(accept&&g.source!=g.dest){
            reorder(config.paths,g.source,g.dest);
            reorder(entries,g.source,g.dest);
            changed();icons();
            NotifyWinEvent(EVENT_OBJECT_REORDER,window,OBJID_CLIENT,CHILDID_SELF);
        }
    }else{
        click=accept&&g.source>=0&&target==g.source;
        if(click&&!reduced){
            // A fast tap may be released before the next swap-chain signal.
            pose.motion.force.x=std::max(.45f,pose.motion.force.x);
            if(target==layout.gearIndex())gear.press.x=std::max(.58f,gear.press.x);
            else if(count())entries[target].press.x=std::max(.58f,entries[target].press.x);
        }
    }
    hover=false;hot=-1;syncEdge();dirty=true;
    if(!undo)move(p);
    if(click){
        if(target==layout.gearIndex())showSettings();
        else open(target);
    }
}
void App::cancel(){
    finish(true);
    hideTip();
    if(keys)keyboard(false);
    hot=insert=-1;hover=false;syncEdge();dirty=true;
}
void App::watchDrag(){
    if(!gesture)return;
    if((GetAsyncKeyState(VK_ESCAPE)&0x8000) || gesture.foreground!=GetForegroundWindow() ||
       GetCapture()!=window){cancel();return;}
    // Background windows cannot count on capture outside their client area.
    // Sample only while a physical button gesture is active.
    if(!gesture.physical)return;
    POINT p{};
    if(!GetCursorPos(&p)){cancel();return;}
    if(p.x!=gesture.last.x||p.y!=gesture.last.y){
        ScreenToClient(window,&p);move(p);
    }
    if(!(GetAsyncKeyState(VK_LBUTTON)&0x8000))finish(false);
}
void App::keyboard(bool enter){
    keys=enter;
    if(enter){
        SetForegroundWindow(window);SetFocus(window);
        focus=std::clamp(focus,0,layout.gearIndex());
        NotifyWinEvent(EVENT_OBJECT_FOCUS,window,OBJID_CLIENT,focus+1);
    }else{
        const auto restore=keyReturn;
        keyReturn=nullptr;
        if(restore && restore!=window && IsWindow(restore) && GetForegroundWindow()==window)
            SetForegroundWindow(restore);
    }
    syncEdge();dirty=true;
}
void App::key(WPARAM code){
    if(code==VK_ESCAPE){cancel();return;}
    if(!keys||blocked())return;
    const bool ctrl=GetKeyState(VK_CONTROL)<0;
    if(ctrl&&code==VK_OEM_COMMA){keyboard(false);showSettings();return;}
    if(code==VK_RETURN||code==VK_SPACE){
        keyboard(false);
        if(focus==layout.gearIndex())showSettings();
        else open(focus);
        return;
    }
    if(code==VK_DELETE){remove(focus);return;}
    if(code==VK_APPS||code==VK_F10){
        POINT p{long(layout.buttonX(focus)),long(pose.y)};
        ClientToScreen(window,&p);menu(p,focus);return;
    }
    const int was=focus;
    const bool sorting=ctrl&&was<count();
    const int length=sorting?count():layout.gearIndex()+1;
    if(code==VK_HOME)focus=0;
    else if(code==VK_END)focus=length-1;
    else if(code==VK_RIGHT||code==VK_LEFT||code==VK_TAB){
        int d=code==VK_LEFT||(code==VK_TAB&&GetKeyState(VK_SHIFT)<0)?-1:1;
        focus=(focus+d+length)%length;
    }
    if(focus!=was){
        if(sorting){
            reorder(config.paths,was,focus);reorder(entries,was,focus);
            changed();icons();
        }
        NotifyWinEvent(EVENT_OBJECT_FOCUS,window,OBJID_CLIENT,focus+1);
        dirty=true;
    }
}
void App::dropFiles(HDROP drop){
    Paths paths;
    auto n=std::min(64u,DragQueryFileW(drop,UINT(-1),nullptr,0));
    for(UINT i=0;i<n;i++){
        UINT length=DragQueryFileW(drop,i,nullptr,0);
        if(!length||length>32767)continue;
        std::wstring path(length+1,0);
        if(DragQueryFileW(drop,i,path.data(),length+1)==length){
            path.resize(length);paths.push_back(std::move(path));
        }
    }
    DragFinish(drop);
    add(std::move(paths),count());
}
void App::powerEvent(DesktopPower::Event event){
    if(!power.update(event))return;
    if(power.paused()){
        ++generation; // Ignore any wallpaper result from the previous desktop.
        firstSignal=0;
        for(auto timer:{checkSource,sampleLayer,reloadSource,refresh,settleDesktop,settlePower,recover})
            KillTimer(window,timer);
    }else{
        nextVisibility=0;
        desk.nextSample=0;
        wallpaperDirty=true;
        desk.backgrounds.clear();
        SetTimer(window,checkSource,2000,nullptr);
        SetTimer(window,refresh,240,nullptr);
        // Docks, external displays and Explorer can reconnect after the
        // resume event. Recheck once without reloading a healthy backdrop.
        SetTimer(window,settleDesktop,1650,nullptr);
    }
    policy();
}

void App::refreshDesktop(bool settling){
    if(power.paused())return;
    if(!gpu||FAILED(gpu->device()->GetDeviceRemovedReason()))recoverGraphics(false);
    const auto before=monitor;
    place();
    if(!settling||monitor!=before||sources.poll())refreshWallpaper();
    if(desk.awake){
        desk.refreshAll(false);
        desk.restoreDesktop(true);
    }
    policy();
}

LRESULT App::handle(UINT msg,WPARAM wp,LPARAM lp){
    if(msg==WM_ERASEBKGND)return 1;
    if(msg==WM_CLOSE){closing=true;return 0;}
    if(!active)return DefWindowProcW(window,msg,wp,lp);
    if(msg==WM_SETTINGCHANGE&&wp==SPI_SETDESKWALLPAPER){
        queueWallpaper(700);
        return 0;
    }
    if(edge.message(msg,wp,lp))policy();
    if(taskbarCreated&&msg==taskbarCreated){trayIcon();ensureEdge();SetTimer(window,refresh,500,nullptr);return 0;}
    POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
    switch(msg){
    case WallpaperFeed::ready:acceptFrame();return 0;
    case WM_COMMAND:
        if(!lp&&wp==widgets::EditDesktop){showSettings();panel.editDesktop();return 0;}
        if(!lp&&wp==widgets::WeatherSettings){showSettings();panel.showComponent(2);return 0;}
        if(!lp && wp==widgets::OpenMaterial){showSettings();panel.focusMaterial();return 0;}
        if(!lp && wp==100){showSettings();return 0;}
        if(!modal && !gesture && !blocked()){
            if(wp==8)refreshWallpaper(true);
            else if(!lp && wp>=20 && wp<=22)selectMaterial(int(wp)-20);
            else if(!lp)desk.handle(LOWORD(wp));
        }
        return 0;
    case WM_GETOBJECT:
        if(LONG(lp)==OBJID_CLIENT){
            std::vector<AccessibleItem> items;
            for(int i=0;i<=layout.gearIndex();++i){
                const bool isGear=i==layout.gearIndex();
                float x=i<count()?layout.slot(0)+entries[i].x.x*layout.pitch():layout.buttonX(i);
                float w=(isGear?21:count()?26:56)*layout.scale,h=(isGear?22:count()?26:20)*layout.scale;
                RECT rect{long(x-w),long(pose.y-h),long(x+w),long(pose.y+h)};
                MapWindowPoints(window,nullptr,reinterpret_cast<POINT*>(&rect),2);
                items.push_back({title(i),rect,keys&&i==focus});
            }
            return accessible(window,wp,lp,items,revision);
        }
        break;
    case accessibleAction:
        if(UINT_PTR(lp)==revision && wp<=WPARAM(layout.gearIndex()) && !gesture && !modal &&
           !blocked() && IsWindowVisible(window)){
            if(wp==WPARAM(layout.gearIndex()))showSettings();
            else open(int(wp));
        }
        return 0;
    case WM_NCHITTEST:
        ScreenToClient(window,&p);return layout.inside(p,pose)?HTCLIENT:HTTRANSPARENT;
    case WM_MOUSEACTIVATE:return MA_NOACTIVATE;
    case WM_SETCURSOR:
        if(LOWORD(lp)==HTCLIENT){
            GetCursorPos(&p);ScreenToClient(window,&p);
            SetCursor(LoadCursorW(nullptr,gesture||hit(p)<0?IDC_SIZEALL:IDC_HAND));return TRUE;
        }
        break;
    case WM_PAINT:{
        PAINTSTRUCT ps{};BeginPaint(window,&ps);EndPaint(window,&ps);return 0;}
    case WM_MOUSEMOVE:move(p);return 0;
    case WM_MOUSELEAVE:
        if(!gesture){hover=false;hot=-1;hideTip();dirty=true;}return 0;
    case WM_LBUTTONDOWN:begin(p);return 0;
    case WM_LBUTTONUP:
        if(gesture){
            if(gesture.foreground!=GetForegroundWindow()||(GetAsyncKeyState(VK_ESCAPE)&0x8000))cancel();
            else{move(p);finish(false);}
        }
        return 0;
    case WM_RBUTTONUP:{
        if(gesture){cancel();return 0;}
        int i=hit(p);
        ClientToScreen(window,&p);menu(p,i);return 0;}
    case WM_CANCELMODE:case WM_KILLFOCUS:if(!modal)cancel();break;
    case WM_CAPTURECHANGED:if(gesture)cancel();break;
    case WM_KEYDOWN:if(!(lp&(1LL<<30)))key(wp);return 0;
    case WM_DROPFILES:dropFiles(HDROP(wp));return 0;
    case trayEvent:
        if(LOWORD(lp)==WM_CONTEXTMENU||(!trayV4&&LOWORD(lp)==WM_RBUTTONUP)){
            p={GET_X_LPARAM(wp),GET_Y_LPARAM(wp)};
            if(!trayV4||(p.x==-1&&p.y==-1))GetCursorPos(&p);
            menu(p,-1,true);
        }else if(LOWORD(lp)==NIN_SELECT||LOWORD(lp)==NIN_KEYSELECT||
                 (!trayV4&&LOWORD(lp)==WM_LBUTTONUP))showSettings();
        return 0;
    case wake:if(wp||config.hidden)showSettings();else reveal();return 0;
    case Work::loaded:{
        auto ready=work.take();
        if(!ready.empty()){
            for(auto& image:ready)
                if(std::find(config.paths.begin(),config.paths.end(),image.path)!=config.paths.end())
                    artwork[image.path]=std::move(image);
            icons();
            panel.sync();
        }
        return 0;}
    case Work::failed:notify(L"无法保存设置，请检查本地数据目录的可写权限和剩余空间。");return 0;
    case WM_SETTINGCHANGE:case WM_THEMECHANGED:{
        if(wp==SPI_SETWORKAREA){SetTimer(window,refresh,150,nullptr);break;}
        const bool wasOpaque=opaque,wasContrast=contrast,wasReduced=reduced;
        preferences();
        if(wasOpaque!=opaque||wasContrast!=contrast||wasReduced!=reduced){
            desk.preferences();
            panel.resetGraphics();
            refreshWallpaper();
        }else if(msg==WM_THEMECHANGED || !wp)queueWallpaper(900);
        break;}
    case WM_WTSSESSION_CHANGE:
        if(wp==WTS_SESSION_LOCK)powerEvent(DesktopPower::Event::Lock);
        if(wp==WTS_SESSION_UNLOCK)powerEvent(DesktopPower::Event::Unlock);
        break;
    case WM_POWERBROADCAST:{
        bool batteryChanged=wp==PBT_APMPOWERSTATUSCHANGE;
        if(wp==PBT_APMSUSPEND)powerEvent(DesktopPower::Event::Suspend);
        if(wp==PBT_APMRESUMEAUTOMATIC)powerEvent(DesktopPower::Event::Resume);
        if(wp==PBT_APMRESUMESUSPEND)powerEvent(DesktopPower::Event::UserResume);
        if(wp==PBT_POWERSETTINGCHANGE&&lp){
            const auto& change=*reinterpret_cast<const POWERBROADCAST_SETTING*>(lp);
            if(change.PowerSetting==GUID_SESSION_DISPLAY_STATUS&&change.DataLength==sizeof(DWORD)){
                DWORD state{};
                memcpy(&state,change.Data,sizeof(state));
                if(state==PowerMonitorOff)powerEvent(DesktopPower::Event::ScreenOff);
                if(state==PowerMonitorOn||state==PowerMonitorDim)powerEvent(DesktopPower::Event::ScreenOn);
            }
            if(change.PowerSetting==GUID_ACDC_POWER_SOURCE)batteryChanged=true;
        }
        if(batteryChanged&&desk.awake&&!power.paused()){
            desk.nextSample=0;
            desk.ambient(true);
            desk.scheduleStacks();
            // Some battery drivers report AC before updating the charge flag.
            // Recheck once, then return to the normal low-frequency sampling.
            if(desk.state.stacked(5)&&(desk.visibleKind(widgets::Kind::System)||desk.visibleKind(widgets::Kind::Battery)))
                SetTimer(window,settlePower,2000,nullptr);
        }
        return TRUE;}
    case WM_DPICHANGED:case WM_DISPLAYCHANGE:SetTimer(window,refresh,140,nullptr);break;
    case WM_TIMER:
        if(wp==settlePower){
            KillTimer(window,settlePower);
            if(desk.awake&&!power.paused()){
                desk.nextSample=0;
                desk.ambient(true);
                desk.scheduleStacks();
            }
            return 0;
        }
        if(wp==migrateStartup&&migrationPending){
            migrationPending=false;
            KillTimer(window,migrateStartup);
            startup::migrateLogin();
            panel.refreshLogin();
        }
        if(wp==retryTray)trayIcon();
        if(wp==retryEdge&&!busy()&&!power.paused()&&ensureEdge())policy();
        if(wp==sampleLayer)requestFrame();
        if(wp==dismiss&&!busy()&&!hover){
            KillTimer(window,dismiss);
            raised=false;dirty=true;
        }
        if(wp==checkSource && !opaque && !blocked() && sources.poll()){
            panel.sync();
            retried=false;
            queueWallpaper(1100);
        }
        if(wp==reloadSource){
            KillTimer(window,reloadSource);
            firstSignal=0;
            if(power.paused())break;
            if(blocked()||gesture||modal||desk.modal)
                SetTimer(window,reloadSource,1500,nullptr);
            else refreshWallpaper();
        }
        if(wp==hint)showTip();
        if(wp==watch)watchDrag();
        if(wp==refresh||wp==settleDesktop){
            KillTimer(window,wp);
            if(power.paused())break;
            if(gesture||modal||desk.modal||std::any_of(desk.cards.begin(),desk.cards.end(),
               [](const auto& card){return card.held;}))
                SetTimer(window,wp,300,nullptr);
            else refreshDesktop(wp==settleDesktop);
        }
        if(wp==recover){
            KillTimer(window,recover);
            if(!gpu)recoverGraphics(true);
        }
        if(wp==100||wp==101){KillTimer(window,wp);writeStats(wp==100?L"first.txt":L"stable.txt");}
        if(wp==102){
            KillTimer(window,wp);
            if(!dirty&&!animating)writeStats(L"settled.txt");
        }
        break;
    }
    return DefWindowProcW(window,msg,wp,lp);
}
LRESULT CALLBACK App::proc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
    auto* app=reinterpret_cast<App*>(GetWindowLongPtrW(w,GWLP_USERDATA));
    if(msg==WM_NCCREATE){
        app=static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(w,GWLP_USERDATA,LONG_PTR(app));app->window=w;
    }
    if(!app)return DefWindowProcW(w,msg,wp,lp);
    try{return app->handle(msg,wp,lp);}
    catch(const std::exception& e){
        app->active=false;app->closing=true;
        MessageBoxA(w,e.what(),"LumaTiles",MB_ICONERROR);
        return 0;
    }
}
}

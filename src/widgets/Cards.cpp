#include "App.h"
#include <windowsx.h>
#include <wtsapi32.h>
#include <shellscalingapi.h>
#include <dwmapi.h>

namespace widgets {
static HMONITOR resolve(const std::wstring& name){
    struct Search {const std::wstring& label; HMONITOR result=nullptr;} q{name};
    if(!name.empty())EnumDisplayMonitors(nullptr,nullptr,[](HMONITOR m,HDC,LPRECT,LPARAM param)->BOOL{
        auto& a=*reinterpret_cast<Search*>(param);
        MONITORINFOEXW mi{};mi.cbSize=sizeof(mi);
        if(GetMonitorInfoW(m,&mi) && mi.szDevice==a.label){a.result=m;return FALSE;}
        return TRUE;
    },LPARAM(&q));
    return q.result?q.result:MonitorFromPoint({},MONITOR_DEFAULTTOPRIMARY);
}
void Card::locate(HMONITOR m){
    info.cbSize=sizeof(info);
    if(!GetMonitorInfoW(m,&info))return;
    monitor=m;
    UINT x=96,y=96;
    GetDpiForMonitor(m,MDT_EFFECTIVE_DPI,&x,&y);
    layout=measure(info.rcWork,x,app->state,view.kind);
    view.wideCard=wideFlag();
    layout.w=px(layout.scale*(view.wideCard?wide:side));
    shape={float(view.wideCard?wide:side),float(side),27,true};
    pose.scale=layout.scale;
    pose.x=layout.width()*.5f;pose.y=layout.height()*.5f;
}
void Card::moveTo(POINT p){
    pos=layout.limit(p);
    SetWindowPos(hwnd,nullptr,pos.x-layout.pad,pos.y-layout.pad,layout.width(),layout.height(),
                SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOCOPYBITS);
    if(edit)layoutEntry();
    dirty=true;
}
void Card::place(bool resizing){
    auto& slot=app->state.slot(index);
    const auto previousLayout=layout;
    const auto previous=previousLayout.rect(pos);
    const auto previousMonitor=monitor;
    const bool wasWide=view.wideCard;
    locate(resolve(slot.monitor));
    layout.wasTemporary=previousLayout.temporary;
    POINT p=!app->preview&&!slot.placed&&!app->state.stacks.empty()?
        layout.fixedPosition(index,app->state):layout.position(id,slot);
    const bool anchor=resizing&&slot.placed&&monitor==previousMonitor&&
                      !previousLayout.preserveAnchor(slot,info.szDevice);
    if(anchor){
        // A card against an edge expands away from it. Avoid shifting a
        // carefully aligned row by normalizing its old width a second time.
        p=layout.limit({slot.x>.5?previous.right-layout.w:previous.left,previous.top});
    }
    if(!slot.placed||anchor){
        std::array<RECT,maxCards> occupied{};
        for(const auto& c:app->cards){
            if(c.index==index||c.monitor!=monitor||!app->state.slot(c.index).visible)continue;
            if(app->state.slot(c.index).placed||(!slot.placed&&c.index<index))occupied[c.index]=c.layout.rect(c.pos);
        }
        RECT dock{};
        if(IsWindowVisible(app->dock))GetWindowRect(app->dock,&dock);
        p=layout.available(p,occupied,dock);
        if(anchor)layout.remember(p,slot,info.szDevice);
    }
    moveTo(p);
    if(previousMonitor!=monitor)reveal.reset();
    else if(wasWide!=view.wideCard&&slot.visible&&IsWindowVisible(hwnd)){
        // Both a settings change and an edit badge resize arrive here.
        // Use the edge retained by the actual, collision-resolved placement.
        const auto current=layout.rect(pos);
        reveal.resize(view.wideCard,std::abs(current.right-previous.right)<
                                    std::abs(current.left-previous.left));
    }
}
void Card::appear(bool replacement){
    if(app->locked||app->state.desktopHidden||monitor==app->fullscreen||
       !app->state.slot(index).visible||!IsWindowVisible(hwnd))return;
    // A quick hide/show can interrupt a page turn or a minus press. Never
    // reveal the outgoing page or resume that old contact on a fresh show.
    previousPage.reset();
    pose.motion.force={};
    view.pressure=0;
    reveal.appear(replacement);
    dirty=true;
}
void Card::draw(){
    dirty=false;
    const auto start=steady_clock::now();
    float dt=std::clamp(duration<float>(start-last).count(),.0001f,moving?.045f:.009f);
    last=start;
    moving=pose.motion.tick(dt,app->glass.response,held,over||held,false,app->reduced);
    if(view.kind==Kind::Photos)moving|=photoTransition(*this);
    if(!view.effects.empty()){
        auto now=GetTickCount64();
        std::erase_if(view.effects,[&](TaskEffect& effect){
            effect.progress=float(now-effect.start)/640.f;
            return app->reduced||effect.progress>=1.f;
        });
        moving|=!view.effects.empty();
    }
    gpu->resize(layout.width(),layout.height());
    auto* bg=app->sharedWallpaper(monitor);
    if(!bg){
        auto& other=app->backgrounds[monitor];
        if(!other){
            other=std::make_unique<luma::Backdrop>();
            if(!app->opaque)other->wallpaper(gpu->device(),monitor,true);
        }
        bg=other.get();
    }
    auto* texture=app->raised||app->opaque?nullptr:bg->view();
    // No visible animation can be drawn until a wallpaper texture arrives.
    if(texture&&!hasSurface&&climate.sky!=Sky::None)SetTimer(app->root(),ambientTimer,50,nullptr);
    hasSurface=texture!=nullptr;
    POINT origin{};ClientToScreen(hwnd,&origin);
    RECT bounds=bg->bounds();OffsetRect(&bounds,-origin.x,-origin.y);
    const auto& state=app->state;
    auto glass=app->glass;
    const int strength=app->previewKind==id?app->previewGlass:state.tileGlass[id];
    if(strength>=0)glass.applyGlassPercent(strength);
    const int ink=state.tileInk[id]<0?state.inkMode:state.tileInk[id];
    auto f=pose.snapshot(glass,layout.width(),layout.height(),bounds,true,!texture,shape);
    StackVisual stack{};
    stack.editScale=layout.scale;stack.editPad=float(layout.pad);
    const int group=state.stackOf(index);
    if(group>=0){
        const auto& pages=state.stacks[group];
        stack.count=pages.pageCount();stack.page=0;
        for(int page=0;page<pages.active;++page)if(pages.included(page))++stack.page;
        stack.hover=dragged?0.f:pose.motion.light.x;
        if(previousPage&&!app->reduced&&!app->contrast){
            const auto now=GetTickCount64();
            if(!slideStarted)slideStarted=now;
            const auto elapsed=now-slideStarted;
            if(elapsed<Reveal::slideMs){
                stack.progress=Reveal::slide(elapsed);
                previousPage->progress=stack.progress;
                stack.direction=slideDirection;
                stack.previous=previousPage.get();
                moving=true;
            }
        }
    }
    if(!stack.previous)previousPage.reset();
    const bool removing=held&&view.pressed==HideCard&&view.hovered==HideCard;
    moving|=reveal.tick(f,dt,app->reduced||app->contrast||app->opaque||
                        dragged||edit||view.entry.active,removing,stack.progress);
    moving|=elastic.tick(f,dt,app->reduced||app->contrast||app->opaque);
    moving|=depth.update(f,dt,app->reduced||app->contrast||app->opaque,
                         app->editing||edit||view.entry.active);
    if(climate.sky!=Sky::None && texture){
        const auto now=GetTickCount64();
        f.rainTime=float((now-app->weatherEpoch)%86400000)/1000.f;
        f.rainAmount=climate.rain();
        f.rainSeed=float(index);
        f.weatherKind=float(int(climate.sky));
        f.weatherStrength=climate.strength;
        weatherLight(f,view.weather,now);
        if(climate.sky==Sky::Fog)condensation.submit(f,now);
    }
    view.contrast=app->contrast;
    // Reuse the background's coarse light map for stable ink selection.
    if(!texture)view.light=false;
    else if(ink)view.light=ink==1;
    else view.light=bg->lightBehind(layout.rect(pos),view.light);
    f.inkTone=!texture||view.contrast?0.f:view.light?-1.f:1.f;
    view.editing=app->editing;
    view.digital=digital();
    if(index>=cardCount&&view.kind==Kind::Music)view.music=app->cards[4].view.music;
    if(view.kind==Kind::Tasks)view.detail.open=view.entry.active;
    if(view.countdown){
        view.detail.open=view.timerDraft>=0;
        if(view.detail.open)view.lastDraft=view.timerDraft;
    }
    if(view.kind==Kind::Weather&&!view.weather.valid)view.detail={};
    if(view.kind==Kind::Music){
        view.detail.open=state.musicCover;
        if(!view.music.track.connected)view.detail.phase=state.musicCover?1.f:0.f;
    }
    moving|=view.detail.tick(dt,app->reduced||app->contrast||app->opaque);
    gpu->draw(f,shape,texture);
    view.hover=pose.motion.light.x;
    view.pressure=f.pressure;
    paint(*gpu,state,view,f.w/shape.width,f.cx+depth.shiftX,f.cy+depth.shiftY,stack);
    gpu->present();
    if(retiring){
        HWND old=std::exchange(retiring,nullptr);
        for(const auto& other:app->cards)if(other.hwnd==old&&!state.slot(other.index).visible){
            ShowWindow(old,SW_HIDE);break;
        }
        if(over){
            TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,hwnd,0};
            TrackMouseEvent(&track);
        }
    }
    if(app->test){
        SetPropW(hwnd,L"StackCount",HANDLE(INT_PTR(stack.count)));
        SetPropW(hwnd,L"WidgetEditing",HANDLE(INT_PTR(view.editing)));
        SetPropW(hwnd,L"StackPage",HANDLE(INT_PTR(stack.page+1)));
        SetPropW(hwnd,L"StackSliding",HANDLE(INT_PTR(stack.previous!=nullptr)));
        SetPropW(hwnd,L"GlassMotion",HANDLE(INT_PTR(app->reduced||app->contrast||app->opaque?1:2)));
        SetPropW(hwnd,L"GlassFrame",HANDLE(INT_PTR(gpu->frames)));
        SetPropW(hwnd,L"GlassMoving",HANDLE(INT_PTR(moving)));
        SetPropW(hwnd,L"DetailOpen",HANDLE(INT_PTR(view.detail.open)));
        SetPropW(hwnd,L"DetailPhase",HANDLE(INT_PTR(std::lround(view.detail.phase*1000))));
        SetPropW(hwnd,L"GlassReveal",HANDLE(INT_PTR(std::lround(1000*std::abs(reveal.zoom-1)))));
        SetPropW(hwnd,L"HasWallpaper",HANDLE(INT_PTR(hasSurface)));
        if(std::hypot(f.dragX,f.dragY)>.001f)SetPropW(hwnd,L"DragObserved",HANDLE(INT_PTR(1)));
        SetPropW(hwnd,L"WeatherAnimation",HANDLE(INT_PTR(1000*climate.rain())));
        SetPropW(hwnd,L"WeatherKind",HANDLE(INT_PTR(f.weatherKind)));
        SetPropW(hwnd,L"WeatherTime",HANDLE(INT_PTR(1+std::lround(1000*f.rainTime))));
        SetPropW(hwnd,L"WeatherWipe",HANDLE(INT_PTR(f.weatherPad)));
        const float stormPhase=std::fmod(f.rainTime,12.f);
        SetPropW(hwnd,L"WeatherPulse",HANDLE(INT_PTR(climate.sky==Sky::Storm&&stormPhase>=3.1f&&stormPhase<=3.65f)));
        SetPropW(hwnd,L"ContentShift",HANDLE(INT_PTR(1000*std::hypot(depth.shiftX,depth.shiftY))));
        SetPropW(hwnd,L"ElasticJoin",HANDLE(INT_PTR(1000*f.joinAmount)));
        SetPropW(hwnd,L"ElasticDrag",HANDLE(INT_PTR(1000*std::hypot(f.dragX,f.dragY))));
        SetPropW(hwnd,L"RainAmount",HANDLE(INT_PTR(1000*f.rainAmount)));
        SetPropW(hwnd,L"SystemCpu",HANDLE(INT_PTR(1+view.telemetry.load().cpu)));
        SetPropW(hwnd,L"SystemRam",HANDLE(INT_PTR(1+view.telemetry.load().memory)));
        SetPropW(hwnd,L"SystemGpu",HANDLE(INT_PTR(1+view.telemetry.load().gpu)));
        SetPropW(hwnd,L"PowerState",HANDLE(INT_PTR(1+int(view.telemetry.battery.presence))));
        if(view.kind==Kind::Battery)
            SetPropW(hwnd,L"AccessoryCount",HANDLE(INT_PTR(view.telemetry.accessories.size()+1)));
        SetPropW(hwnd,L"GlassPreset",HANDLE(INT_PTR(glass.preset+1)));
        SetPropW(hwnd,L"GlassPercent",HANDLE(INT_PTR(glass.glassPercent()+1)));
    }
    if(view.kind==Kind::Calendar&&app->test){
        if(view.hovered<None)SetPropW(hwnd,L"DateHover",HANDLE(INT_PTR(None-view.hovered)));
        else RemovePropW(hwnd,L"DateHover");
    }
    if(view.countdown&&app->test)SetPropW(hwnd,L"TimerDraft",HANDLE(INT_PTR(view.timerDraft+1)));
    if(view.kind==Kind::Tasks && app->test){
        SetPropW(hwnd,L"TaskFirstRow",HANDLE(INT_PTR(view.firstTask+1)));
        if(view.effects.empty())RemovePropW(hwnd,L"TaskEffect");
        else SetPropW(hwnd,L"TaskEffect",HANDLE(INT_PTR(1+view.effects.back().progress*1000)));
        if(edit)SetPropW(hwnd,L"TaskEntryLength",HANDLE(INT_PTR(view.entry.text.size()+1)));
        else RemovePropW(hwnd,L"TaskEntryLength");
    }
    if(view.kind==Kind::Music && app->test){
        const auto& v=view.music;
        const auto& t=v.track;
        auto sample=[&](PCWSTR name,INT_PTR value){
            if(value)SetPropW(hwnd,name,HANDLE(value));else RemovePropW(hwnd,name);
        };
        sample(L"MusicConnected",t.connected);
        sample(L"MusicPlaying",t.playing);
        sample(L"MusicBuffering",t.buffering);
        sample(L"MusicPosition",t.positionMs+1);
        sample(L"MusicDuration",v.durationMs);
        sample(L"MusicMeter",INT_PTR(t.levels.back()*1000.f));
        sample(L"MusicLyricHover",view.hovered==MusicLyrics);
        sample(L"MusicLine",v.current+1);
        sample(L"MusicCover",t.cover?1:0);
        sample(L"MusicEstimated",t.estimated);
        sample(L"MusicTimed",v.lyrics&&std::any_of(v.lyrics->begin(),v.lyrics->end(),
                          [](const auto& row){return !row.words.empty();}));
        sample(L"MusicLyricsReady",v.lyrics&&!v.lyrics->empty());
    }
    if(id==3){
        const auto& v=view.weather;
        if(app->test){
            SetPropW(hwnd,L"WeatherReady",HANDLE(INT_PTR(v.valid && !v.loading && v.error.empty())));
            SetPropW(hwnd,L"WeatherIdle",HANDLE(INT_PTR(city().empty() && weather.idle() &&
                !v.valid && !v.loading && v.error.empty() && v.city.empty())));
        }
        else {
            const auto status=v.loading?L"正在更新":!v.error.empty()?v.error.c_str():v.valid?L"已更新":
                v.city.empty()?L"未设置城市":L"等待手动刷新";
            if(weatherStatus!=status){
                weatherStatus=status;
                SetWindowTextW(hwnd,(std::wstring(L"天气 · ")+status).c_str());
            }
        }
    }
}
bool Card::inside(POINT p)const{
    if(editAction(p)!=None)return true;
    const float zoom=pose.zoomAt(view.pressure)*reveal.zoom;
    return luma::inside(shape,(p.x-pose.x-reveal.shiftX)/zoom+shape.width*.5f,
                        (p.y-pose.y-reveal.shiftY)/zoom+shape.height*.5f);
}
int Card::target(POINT p)const{
    if(app->editing)return editAction(p);
    if(!inside(p))return None;
    if(id==0&&!view.countdown&&app->state.groupOf(index)>=0&&!app->state.stacked(index))return None;
    const float zoom=pose.zoomAt(view.pressure)*reveal.zoom;
    return hit(app->state,view,(p.x-pose.x-reveal.shiftX-depth.shiftX)/zoom+shape.width*.5f,
               (p.y-pose.y-reveal.shiftY-depth.shiftY)/zoom+shape.height*.5f);
}
void Card::pointer(POINT p){
    const bool wasOver=over;
    const int priorAction=view.hovered;
    POINT screen=p;ClientToScreen(hwnd,&screen);
    // Leaving an edit button cancels the click without turning it into a move.
    const bool badge=app->editing&&(view.pressed==HideCard||view.pressed==ChangeWidth);
    if(held&&!dragged&&!badge && (std::abs(screen.x-grab.x)>=GetSystemMetricsForDpi(SM_CXDRAG,GetDpiForWindow(hwnd)) ||
                         std::abs(screen.y-grab.y)>=GetSystemMetricsForDpi(SM_CYDRAG,GetDpiForWindow(hwnd)))){
        if(view.pressed>=ShelfFile&&view.pressed<ShelfFile+personal::rows){
            if(GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON)?VK_RBUTTON:VK_LBUTTON)&0x8000)
                dragShelfItem(*this,view.pressed);
            else closeGesture(false);
            return;
        }
        dragged=true;
        view.pressed=None;
    }
    if(dragged&&app->editing){
        drop=screen;
        app->previewMove(*this,screen,false);
        p=screen;ScreenToClient(hwnd,&p);
    }else if(dragged&&!app->state.locked){
        HMONITOR m=MonitorFromPoint(screen,MONITOR_DEFAULTTONEAREST);
        if(m!=monitor)locate(m);
        std::array<RECT,maxCards> rects{};
        for(const auto& c:app->cards)if(c.index!=index && c.monitor==monitor && IsWindowVisible(c.hwnd))
            rects[c.index]=c.layout.rect(c.pos);
        auto dest=layout.snap({screen.x-px(gripX*layout.scale),screen.y-px(gripY*layout.scale)},rects);
        if(dest.x!=pos.x||dest.y!=pos.y)moveTo(dest);
        p=screen;ScreenToClient(hwnd,&p);
    }
    if(dragged&&(app->editing||!app->state.locked)){
        drop=screen;
        updateElastic(*this,screen);
    }
    // Isolated probes supply their own moves without moving the system cursor.
    if(!over&&!(view.kind==Kind::Music&&app->music.synthetic)&&
       !(app->test&&app->state.stackOf(index)>=0)&&
       !(app->test&&app->preview&&(view.kind==Kind::Calendar||view.kind==Kind::Weather))){
        TRACKMOUSEEVENT tracking{sizeof(tracking),TME_LEAVE,hwnd,0};
        TrackMouseEvent(&tracking);
    }
    over=inside(p);
    pose.dx=p.x-pose.x;pose.dy=p.y-pose.y;
    if(climate.sky==Sky::Fog&&hasSurface&&over&&!held&&!app->editing){
        const float zoom=pose.zoomAt(view.pressure)*reveal.zoom;
        dirty|=condensation.trace((pose.dx-reveal.shiftX)/zoom,(pose.dy-reveal.shiftY)/zoom,GetTickCount64());
    }else condensation.end();
    view.hovered=dragged?None:target(p);
    dirty|=held||wasOver!=over||priorAction!=view.hovered;
}
void Card::closeGesture(bool commit){
    if(!held)return;
    releaseElastic(*this,!commit);
    held=false;
    KillTimer(hwnd,watchdog);
    if(GetCapture()==hwnd)ReleaseCapture();
    view.pressed=None;
    auto restorePlacement=[&]{place();app->resolveOverlaps(false);};
    if(dragged&&app->editing){
        app->cancelDrag();
        if(commit)app->previewMove(*this,drop,true);
        else restorePlacement();
    }else if(dragged&&!app->state.locked){
        if(commit){
            // Quick drops and unrelated pairs must not bury a card under
            // another one. Preserve ordinary edge snapping and partial overlap.
            const RECT body=layout.rect(pos);
            std::array<RECT,maxCards> others{};
            bool covered=false;
            for(const auto& c:app->cards)if(&c!=this&&c.monitor==monitor&&app->state.slot(c.index).visible){
                auto& other=others[c.index];other=c.layout.rect(c.pos);
                RECT hit{};
                if(IntersectRect(&hit,&body,&other))
                    covered|=10LL*(hit.right-hit.left)*(hit.bottom-hit.top)>7LL*layout.h*std::min(layout.w,c.layout.w);
            }
            if(covered){
                RECT bar{};
                if(IsWindowVisible(app->dock))GetWindowRect(app->dock,&bar);
                const auto free=layout.available(pos,others,bar);
                // No valid drop. Never commit a temporary position on a
                // borrowed monitor over the user's remembered home screen.
                if(free.x==pos.x&&free.y==pos.y)commit=false;
                else moveTo(free);
            }
        }
        if(commit){
            app->rememberLayout(app->state.capture(L""));
            layout.remember(pos,app->state.slot(index),info.szDevice);
            app->save();
        }else restorePlacement();
    }
    dragged=false;
    dirty=true;
}
void Card::page(int amount){
    if(personalKind(view.kind))return personalScroll(*this,amount);
    if(id==1){
        if(view.hovered<None)view.hovered=None;
        view.monthDelta=std::clamp(view.monthDelta+amount,-1200,1200);
        if(app->test)SetPropW(hwnd,L"MonthOffset",HANDLE(INT_PTR(view.monthDelta)));
    }else if(id==2){
        view.firstTask=std::clamp(view.firstTask+amount,0,std::max(0,int(app->state.tasks.size())-4));
        if(keyMode)view.focus=view.firstTask<int(app->state.tasks.size())?view.firstTask:Add;
    }
    dirty=true;
}
void Card::activate(int action){
    if(action==HideCard||action==ChangeWidth){command(action);return;}
    if(personalKind(view.kind))return personalAction(*this,action);
    if(action==MusicCover&&view.kind==Kind::Music&&view.music.track.connected){
        app->music.setCoverMode(*app,!app->state.musicCover);
        return;
    }
    if(action==WeatherDetail&&view.kind==Kind::Weather&&view.weather.valid){
        view.detail.open=!view.detail.open;
        view.hovered=None;dirty=true;
        return;
    }
    if(view.countdown&&action>=TimerToggle&&action<=TimerLast){
        if(view.timerDraft>=0){
            if(action>=TimerHourUp){
                view.timerDraft=Countdown::roll(view.timerDraft,(action-TimerHourUp)%3,action<TimerHourDown?1:-1);
            }else if(action==TimerReset)view.timerDraft=-1;
            else if(view.timerDraft>0)app->countdownAction(action,std::exchange(view.timerDraft,-1));
        }else if(action==TimerReset&&view.timer.phase==TimerPhase::Ready){
            view.timerDraft=view.timer.duration;
        }else app->countdownAction(action);
        if(keyMode&&view.timerDraft<0)view.focus=TimerToggle;
        view.hovered=None;
        dirty=true;
        return;
    }
    if(id==2&&action>=EditTaskBase){command(EditItem,action-EditTaskBase);return;}
    if(view.kind==Kind::Music){app->music.action(*app,action,hwnd);return;}
    if(id==2&&action>=0&&action<Add)action=commitOtherEntries(action);
    if(action==Add)command(AddItem);
    else if(action==TaskSave||action==TaskCancel)finishEntry(action==TaskSave);
    else if(action==ToggleClock)command(ToggleDisplay);
    else if(action==Today)page(-view.monthDelta);
    else if(action==Previous)page(-1);
    else if(action==Next)page(1);
    else if(action>=0 && action<int(app->state.tasks.size())){
        auto& task=app->state.tasks[action];task.done=!task.done;
        std::erase_if(view.effects,[&](auto& e){return e.id==action;});
        if(!app->reduced)view.effects.push_back({action,GetTickCount64(),0});
        app->save();dirty=true;
    }
}
void Card::keyboard(WPARAM v){
    if(v==VK_ESCAPE&&view.kind==Kind::Music&&view.music.track.connected&&view.detail.open){
        closeGesture(false);app->music.setCoverMode(*app,false);return;
    }
    if(v==VK_ESCAPE&&view.detail.open&&view.kind==Kind::Weather){
        closeGesture(false);view.detail.open=false;dirty=true;return;
    }
    if(v==VK_ESCAPE&&view.timerDraft>=0){
        closeGesture(false);view.timerDraft=-1;view.focus=keyMode?TimerToggle:None;dirty=true;return;
    }
    if(v==VK_ESCAPE){closeGesture(false);view.focus=None;keyMode=false;dirty=true;restoreFocus();return;}
    if(!keyMode || held || app->modal)return;
    if(v==VK_RETURN||v==VK_SPACE){activate(view.focus);return;}
    if(v==VK_APPS || (v==VK_F10 && GetKeyState(VK_SHIFT)<0)){
        menu({pos.x+layout.w/2,pos.y+layout.h/2},view.focus);return;
    }
    if(v==VK_F2 && id==2){command(EditItem,view.focus);return;}
    if(v==VK_DELETE && id==2){command(RemoveItem,view.focus);return;}
    const int step=(v==VK_LEFT||v==VK_UP||(v==VK_TAB&&GetKeyState(VK_SHIFT)<0))?-1:
                   (v==VK_RIGHT||v==VK_DOWN||v==VK_TAB)?1:0;
    if(!step)return;
    if(view.countdown){
        const int n=view.timerDraft>=0?TimerLast-TimerToggle+1:2;
        view.focus=TimerToggle+(view.focus-TimerToggle+step+n)%n;
    }else if(view.kind==Kind::Music){
        const auto& t=view.music.track;
        auto enabled=[&](int action){
            if(action==MusicCover)return t.connected;
            return action==MusicLyrics||(action==MusicPlay?t.canToggle:action==MusicPrev?t.canPrev:t.canNext);
        };
        constexpr int actions=MusicCover-MusicPrev+1;
        do {view.focus=MusicPrev+(view.focus-MusicPrev+step+actions)%actions;}while(!enabled(view.focus));
    }else if(id==1){
        int n=view.focus==Previous?0:view.focus==Today?1:2;
        view.focus=std::array<int,3>{Previous,Today,Next}[(n+step+3)%3];
    }else if(id==2){
        int n=int(app->state.tasks.size());
        int a=((view.focus==Add?n:view.focus)+step+n+1)%(n+1);
        view.focus=a==n?Add:a;
        if(a<n)view.firstTask=std::clamp(view.firstTask,std::max(0,a-3),a);
    }
    dirty=true;
}
LRESULT Card::event(UINT msg,WPARAM wp,LPARAM lp){
    auto& a=*app;
    POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
    if(!a.awake)return DefWindowProcW(hwnd,msg,wp,lp);
    if(index==0 && msg==a.taskbar){
        SetTimer(hwnd,refresh,400,nullptr);return 0;
    }
    switch(msg){
    case WM_PAINT:{PAINTSTRUCT ps{};BeginPaint(hwnd,&ps);EndPaint(hwnd,&ps);return 0;}
    case WM_ERASEBKGND:return 1;
    case WM_NCHITTEST:ScreenToClient(hwnd,&p);return inside(p)?HTCLIENT:HTTRANSPARENT;
    case WM_MOUSEACTIVATE:return MA_NOACTIVATE;
    case WM_SETCURSOR:
        if(LOWORD(lp)==HTCLIENT){
            GetCursorPos(&p);ScreenToClient(hwnd,&p);
            const int action=target(p);
            auto cursor=action==NoteOpen?IDC_IBEAM:dragged?IDC_SIZEALL:action==MusicLyrics||action<None?IDC_ARROW:
                        action!=None?IDC_HAND:!a.editing&&a.state.locked?IDC_ARROW:IDC_SIZEALL;
            SetCursor(LoadCursorW(nullptr,cursor));return TRUE;
        }
        break;
    case WM_MOUSEMOVE:
        // Moving the HWND itself can queue a new cursor position. An
        // unbuttoned move is never a drag sample. The button-up or capture
        // watchdog resolves the gesture even if it ended outside the card.
        if(!a.modal&&(!held||(wp&MK_LBUTTON)))pointer(p);
        return 0;
    case WM_MOUSELEAVE:over=false;condensation.end();view.hovered=None;dirty=true;return 0;
    case WM_LBUTTONDOWN:
        if(!held && !a.modal && inside(p)){
            if(edit && target(p)==None){SetFocus(edit);return 0;}
            pointer(p);
            grab=p;ClientToScreen(hwnd,&grab);
            gripX=(grab.x-pos.x)/layout.scale;gripY=(grab.y-pos.y)/layout.scale;
            held=true;view.pressed=target(p);dirty=true;
            previousForeground=GetForegroundWindow();
            SetCapture(hwnd);SetTimer(hwnd,watchdog,35,nullptr);
        }
        return 0;
    case WM_LBUTTONUP:
        if(held){
            pointer(p);
            int action=view.pressed;
            bool keep=previousForeground==GetForegroundWindow()&&!(GetAsyncKeyState(VK_ESCAPE)&0x8000);
            bool run=keep&&!dragged&&action>=0&&action==target(p);
            if(run&&!a.reduced)pose.motion.force.x=std::max(.45f,pose.motion.force.x);
            closeGesture(keep);
            if(run)activate(action);
        }
        return 0;
    case WM_RBUTTONUP:{
        if(edit)return 0;
        if(held){closeGesture(false);return 0;}
        const int task=target(p);ClientToScreen(hwnd,&p);menu(p,task>=EditTaskBase?task-EditTaskBase:task);return 0;}
    case WM_MOUSEWHEEL:
        if(edit||a.state.desktopHidden||!a.state.slot(index).visible)return 0;
        if(!a.modal&&!held){
            wheel+=GET_WHEEL_DELTA_WPARAM(wp);
            if(std::abs(wheel)>=WHEEL_DELTA){
                const int steps=-wheel/WHEEL_DELTA;wheel%=WHEEL_DELTA;
                if(view.countdown&&view.timerDraft>=0&&!a.editing){
                    POINT local=p;ScreenToClient(hwnd,&local);
                    const int col=std::clamp(int(((local.x-layout.pad)/layout.scale-12.f)/48.f),0,2);
                    view.timerDraft=Countdown::roll(view.timerDraft,col,-steps);
                    dirty=true;return 0;
                }
                const bool shift=(GET_KEYSTATE_WPARAM(wp)&MK_SHIFT)!=0;
                const bool scrollList=id==2&&a.state.tasks.size()>4;
                if((shift==scrollList)&&a.cycleStack(index,steps<0?-1:1))return 0;
                if(!a.editing)page(steps);
            }
        }
        return 0;
    case WM_CAPTURECHANGED: case WM_CANCELMODE:closeGesture(false);return 0;
    case WM_KILLFOCUS:keyMode=false;view.focus=None;dirty=true;closeGesture(false);break;
    case WM_KEYDOWN:
        if(!keyMode)break;
        if(!(lp&(1LL<<30)))keyboard(wp);
        return 0;
    case WM_COMMAND:
        if(edit&&HWND(lp)==edit){if(HIWORD(wp)==EN_CHANGE)readEntry();return 0;}
        if(!a.modal)command(LOWORD(wp));return 0;
    case endEntry:
        if(edit&&HWND(lp)==edit){
            if(wp==2){if(GetFocus()!=edit)finishEntry(true,false);}
            else finishEntry(wp==1);
        }
        return 0;
    case WM_CLOSE:if(!a.modal)command(HideCard);return 0;
    case WM_ENDSESSION:
        if(wp&&edit&&view.kind==Kind::Note)finishNote(true,false);
        break;
    case changed:a.restoreDesktop();return 0;
    case WM_SIZE:
        if(wp==SIZE_MINIMIZED&&a.state.slot(index).visible)
            SetTimer(a.root(),desktopTimer,120,nullptr);
        break;
    case musicChanged:if(index==0)a.music.poll(a);return 0;
    case photoReady:if(index==0)a.personal.finish(a);return 0;
    case WM_DPICHANGED:
        // The shared host already coalesces desktop-wide broadcasts.
        if(!a.locked)SetTimer(a.root(),refresh,250,nullptr);
        break;
    case WM_TIMECHANGE:a.clock();a.scheduleStacks();break;
    case WM_TIMER:
        if(wp==photoTimer&&view.kind==Kind::Photos){a.personal.request(a,1,true);return 0;}
        if((wp==desktopFrameTimer||wp==desktopTimer)&&index==0){
            KillTimer(hwnd,wp);
            a.restoreDesktop(true);
        }
        if(wp==smartTimer&&index==0)a.smartStacks();
        if(wp==ambientTimer&&index==0)a.ambient();
        if(wp==caretTimer&&edit){
            view.entry.caret=!view.entry.caret;
            dirty=true;
        }
        if(wp==musicTimer&&index==0)a.music.poll(a);
        if(wp==forecastTimer && id==3 && !a.modal)weather.poll(a);
        if(wp==tick)a.clock();
        if(wp==refresh&&!a.modal && std::none_of(a.cards.begin(),a.cards.end(),[](auto& c){return c.held;})){
            KillTimer(hwnd,refresh);
            if(a.locked)break;
            a.refreshAll(true);
            a.restoreDesktop(true);
        }
        if(wp==settle){KillTimer(hwnd,settle);a.report(L"widgets-settled.txt");}
        if(wp==watchdog&&held){
            if((GetAsyncKeyState(VK_ESCAPE)&0x8000)||previousForeground!=GetForegroundWindow()){
                closeGesture(false);
            }else if(!a.test){
                // A non-activating window may miss release outside its bounds.
                int button=GetSystemMetrics(SM_SWAPBUTTON)?VK_RBUTTON:VK_LBUTTON;
                if(!(GetAsyncKeyState(button)&0x8000)){
                    closeGesture(dragged);
                }else if(GetCursorPos(&p)){
                    ScreenToClient(hwnd,&p);
                    if(!inside(p))pointer(p);
                }
            }
        }
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
LRESULT CALLBACK Card::proc(HWND hwnd,UINT msg,WPARAM w,LPARAM l){
    Card* c=reinterpret_cast<Card*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if(msg==WM_NCCREATE){
        c=static_cast<Card*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,LONG_PTR(c));c->hwnd=hwnd;
    }
    if(!c)return DefWindowProcW(hwnd,msg,w,l);
    try{return c->event(msg,w,l);}
    catch(...){c->closeGesture(false);c->app->warn(L"小组件操作失败，请从菜单恢复默认布局。");return 0;}
}
} // namespace widgets

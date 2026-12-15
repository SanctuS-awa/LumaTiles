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
    layout=measure(info.rcWork,x,app->state.zoom,id);
    pose.scale=layout.scale;
    pose.x=layout.width()*.5f;pose.y=layout.height()*.5f;
}
void Card::moveTo(POINT p){
    pos=layout.limit(p);
    SetWindowPos(hwnd,nullptr,pos.x-layout.pad,pos.y-layout.pad,layout.width(),layout.height(),
                SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOCOPYBITS);
    dirty=true;
}
void Card::place(){
    const auto& slot=app->state.slots[id];
    locate(resolve(slot.monitor));
    POINT p=layout.position(id,slot);
    if(id==3 && !slot.placed){
        // A floating Dock may already occupy the third row. Never move an
        // existing card or a user-placed weather widget to make space.
        RECT dock{};
        GetWindowRect(app->dock,&dock);
        auto free=[&](POINT at){
            RECT r=layout.rect(at),overlap{};
            if(IntersectRect(&overlap,&r,&dock))return false;
            for(int i=0;i<id;++i)if(app->state.slots[i].visible){
                const Card& c=app->cards[i];
                RECT other=c.layout.rect(c.pos);
                if(IntersectRect(&overlap,&r,&other))return false;
            }
            return true;
        };
        if(!free(p)){
            const LONG left=p.x-layout.w-px(gap*layout.scale);
            for(int row=0;row<3;++row){
                auto q=layout.limit({left,layout.work.top+px(24*layout.scale)+row*px((side+gap)*layout.scale)});
                if(free(q)){p=q;break;}
            }
        }
    }
    moveTo(p);
}
void Card::draw(){
    dirty=false;
    const auto start=steady_clock::now();
    float dt=std::clamp(duration<float>(start-last).count(),.0001f,moving?.045f:.009f);
    last=start;
    moving=pose.motion.tick(dt,app->glass.response,held,over||held,false,app->reduced);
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
    POINT origin{};ClientToScreen(hwnd,&origin);
    RECT bounds=bg->bounds();OffsetRect(&bounds,-origin.x,-origin.y);
    const auto& state=app->state;
    const auto f=pose.snapshot(app->glass,layout.width(),layout.height(),bounds,true,!texture,shape);
    view.contrast=app->contrast;
    // Readability is a foreground concern. Nothing below changes the glass.
    if(!texture)view.light=false;
    else if(state.inkMode)view.light=state.inkMode==1;
    else view.light=bg->lightBehind(layout.rect(pos),view.light);
    gpu->draw(f,shape,texture);
    view.hover=pose.motion.light.x;
    view.pressure=f.pressure;
    paint(*gpu,state,view,f.w/shape.width,pose.x,pose.y);
    gpu->present();
    if(app->test)SetPropW(hwnd,L"GlassPreset",HANDLE(INT_PTR(app->glass.preset+1)));
    if(id==3){
        const auto& v=view.weather;
        if(app->test){
            SetPropW(hwnd,L"WeatherReady",HANDLE(INT_PTR(v.valid && !v.loading && v.error.empty())));
            SetPropW(hwnd,L"WeatherIdle",HANDLE(INT_PTR(app->state.city.empty() && app->weather.idle() &&
                !v.valid && !v.loading && v.error.empty() && v.city.empty())));
        }
        else {
            const auto status=v.loading?L"正在更新":!v.error.empty()?v.error.c_str():v.valid?L"已更新":
                v.city.empty()?L"选择城市":L"等待手动刷新";
            if(weatherStatus!=status){
                weatherStatus=status;
                SetWindowTextW(hwnd,(std::wstring(L"天气 · ")+status).c_str());
            }
        }
    }
}
bool Card::inside(POINT p)const{
    const float zoom=pose.zoomAt(view.pressure);
    return luma::inside(shape,(p.x-pose.x)/zoom+shape.width*.5f,(p.y-pose.y)/zoom+shape.height*.5f);
}
int Card::target(POINT p)const{
    if(!inside(p))return None;
    const float zoom=pose.zoomAt(view.pressure);
    return hit(app->state,view,(p.x-pose.x)/zoom+shape.width*.5f,(p.y-pose.y)/zoom+shape.height*.5f);
}
void Card::pointer(POINT p){
    POINT screen=p;ClientToScreen(hwnd,&screen);
    if(held&&!dragged && (std::abs(screen.x-grab.x)>=GetSystemMetricsForDpi(SM_CXDRAG,GetDpiForWindow(hwnd)) ||
                         std::abs(screen.y-grab.y)>=GetSystemMetricsForDpi(SM_CYDRAG,GetDpiForWindow(hwnd)))){
        dragged=true;
        view.pressed=None;
    }
    if(dragged&&!app->state.locked){
        HMONITOR m=MonitorFromPoint(screen,MONITOR_DEFAULTTONEAREST);
        if(m!=monitor)locate(m);
        std::array<RECT,cardCount> rects{};
        for(const auto& c:app->cards)if(c.id!=id && c.monitor==monitor && IsWindowVisible(c.hwnd))
            rects[c.id]=c.layout.rect(c.pos);
        auto dest=layout.snap({screen.x-px(gripX*layout.scale),screen.y-px(gripY*layout.scale)},rects);
        if(dest.x!=pos.x||dest.y!=pos.y)moveTo(dest);
        p=screen;ScreenToClient(hwnd,&p);
    }
    if(!over){
        TRACKMOUSEEVENT tracking{sizeof(tracking),TME_LEAVE,hwnd,0};
        TrackMouseEvent(&tracking);
    }
    over=inside(p);
    pose.dx=p.x-pose.x;pose.dy=p.y-pose.y;
    view.hovered=dragged?None:target(p);
    dirty=true;
}
void Card::closeGesture(bool commit){
    if(!held)return;
    held=false;
    KillTimer(hwnd,watchdog);
    if(GetCapture()==hwnd)ReleaseCapture();
    view.pressed=None;
    if(dragged&&!app->state.locked){
        if(commit){
            layout.remember(pos,app->state.slots[id],info.szDevice);
            app->save();
        }else place();
    }
    dragged=false;
    dirty=true;
}
void Card::page(int amount){
    if(id==1){
        view.monthDelta=std::clamp(view.monthDelta+amount,-1200,1200);
        if(app->test)SetPropW(hwnd,L"MonthOffset",HANDLE(INT_PTR(view.monthDelta)));
    }else if(id==2){
        view.firstTask=std::clamp(view.firstTask+amount,0,std::max(0,int(app->state.tasks.size())-4));
        if(keyMode)view.focus=view.firstTask<int(app->state.tasks.size())?view.firstTask:Add;
    }
    dirty=true;
}
void Card::activate(int action){
    if(action==Add)command(AddItem);
    else if(action==ToggleClock)command(ToggleDisplay);
    else if(action==WeatherCity)command(ChooseCity);
    else if(action==Today)page(-view.monthDelta);
    else if(action==Previous)page(-1);
    else if(action==Next)page(1);
    else if(action>=0 && action<int(app->state.tasks.size())){
        auto& task=app->state.tasks[action];task.done=!task.done;
        app->save();dirty=true;
    }
}
void Card::keyboard(WPARAM v){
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
    if(id==1){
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
    if(id==0 && msg==a.taskbar){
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
            auto cursor=dragged?IDC_SIZEALL:target(p)!=None?IDC_HAND:a.state.locked?IDC_ARROW:IDC_SIZEALL;
            SetCursor(LoadCursorW(nullptr,cursor));return TRUE;
        }
        break;
    case WM_MOUSEMOVE:if(!a.modal)pointer(p);return 0;
    case WM_MOUSELEAVE:over=false;view.hovered=None;dirty=true;return 0;
    case WM_LBUTTONDOWN:
        if(!held && !a.modal && inside(p)){
            pointer(p);
            grab=p;ClientToScreen(hwnd,&grab);
            gripX=(grab.x-pos.x)/layout.scale;gripY=(grab.y-pos.y)/layout.scale;
            held=true;view.pressed=target(p);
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
        if(held){closeGesture(false);return 0;}
        const int task=target(p);ClientToScreen(hwnd,&p);menu(p,task);return 0;}
    case WM_MOUSEWHEEL:
        if(!a.modal&&!held){
            wheel+=GET_WHEEL_DELTA_WPARAM(wp);
            if(std::abs(wheel)>=WHEEL_DELTA){page(-wheel/WHEEL_DELTA);wheel%=WHEEL_DELTA;}
        }
        return 0;
    case WM_CAPTURECHANGED: case WM_CANCELMODE:closeGesture(false);return 0;
    case WM_KILLFOCUS:keyMode=false;view.focus=None;dirty=true;closeGesture(false);break;
    case WM_KEYDOWN:
        if(!keyMode)break;
        if(!(lp&(1LL<<30)))keyboard(wp);
        return 0;
    case WM_COMMAND:if(!a.modal)command(LOWORD(wp));return 0;
    case WM_CLOSE:if(!a.modal)command(showCommand(id));return 0;
    case changed:a.restoreDesktop();return 0;
    case WM_SETTINGCHANGE:
        // The shared Dock host handles wallpaper and appearance separately.
        if(wp!=SPI_SETWORKAREA)break;
        [[fallthrough]];
    case WM_DISPLAYCHANGE:case WM_DPICHANGED:
        SetTimer(a.root(),refresh,250,nullptr);break;
    case WM_TIMECHANGE:a.clock();break;
    case WM_POWERBROADCAST:
        if(wp==PBT_APMRESUMEAUTOMATIC||wp==PBT_APMRESUMESUSPEND)SetTimer(a.root(),refresh,350,nullptr);
        break;
    case WM_TIMER:
        if(wp==forecastTimer && !a.modal)a.weather.poll(a);
        if(wp==tick)a.clock();
        if(wp==refresh&&!a.modal && std::none_of(a.cards.begin(),a.cards.end(),[](auto& c){return c.held;})){
            KillTimer(hwnd,refresh);a.refreshAll(true);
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

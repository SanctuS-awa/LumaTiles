#include "Backdrop.h"
#include "Edge.h"
#include "Evidence.h"
#include "Panel.h"
#include "Scenes.h"
#include <windowsx.h>
#include <imm.h>
#include <commdlg.h>
#include <shellapi.h>
#include <roapi.h>
#include <chrono>
#include <memory>
#include <sstream>
#include <iomanip>
#include <cmath>
#include <algorithm>
namespace luma {
namespace fs=std::filesystem;
using Clock=std::chrono::steady_clock;
constexpr UINT change=WM_APP+1, frameArrived=WM_APP+2;
constexpr DWORD stageStyle=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX;
constexpr DWORD commonEx=WS_EX_NOREDIRECTIONBITMAP;
static RECT workArea(HMONITOR m){
    MONITORINFO info{};info.cbSize=sizeof(info);
    GetMonitorInfoW(m,&info);return info.rcWork;
}
struct Options {
    std::wstring command;
    fs::path out;
    bool warp=false;
    bool test()const{return command==L"--evidence"||command==L"--holdout"||command==L"--bench"||command==L"--bench-trace";}
    Options(){
        int n{};auto args=CommandLineToArgvW(GetCommandLineW(),&n);
        for(int i=1;i<n;i++){
            std::wstring a=args[i];
            if(a==L"--warp")warp=true;
            else if(a==L"--wallpaper") command=a;
            else if(i+1<n && (a==L"--bench"||a==L"--bench-trace"||a==L"--holdout"||a==L"--evidence"||
                a==L"--record"||a==L"--idle"||a==L"--wall-idle")){
                command=a;out=args[++i];
            }
        }
        LocalFree(args);
    }
};
struct App {
    Options options;
    HWND window{};
    Settings s;
    Pose pose;
    std::unique_ptr<Renderer> gpu;
    Panel panel;
    Edge edge;
    Backdrop background;
    Scene scene;
    Recorder recorder;
    std::wstring file,problem;
    HMONITOR monitor{};
    float dpi=1;
    int appliedScene=-1,appliedShape=-1;
    unsigned width=0,height=0,loads=0;
    bool interactive=false,closing=false,desktop=false,reduce=false,drag=false,hover=false;
    bool liveAllowed=false,waiting=false,dirty=true,animating=false,raised=false,full=false,layer=false;
    bool suspended=false,compare=false,needsPlacement=false;
    POINT origin{},last{},saved{};
    float grabX=0,grabY=0,homeX=0,homeY=0;
    Clock::time_point previous=Clock::now();
    bool idleTest() const { return options.command==L"--idle" || options.command==L"--wall-idle"; }
    int px(float value)const{return int(std::round(value*dpi));}
    void preferences(){
        BOOL animation=TRUE; SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animation,0);
        reduce=animation==FALSE;
    }
    void status(){
        std::wstring text=desktop?(problem.empty()?background.status():problem):gpu->adapter();
        if(desktop && s.scene==8) text=L"简化材质 · 无桌面取样";
        if(desktop && layer && s.scene==6) text=L"临时唤出 · 简化材质";
        if(!desktop && !problem.empty()) text=problem;
        auto sh=shapes[s.shape];
        text+=L"\n"+std::to_wstring(int(sh.width))+L" × "+std::to_wstring(int(sh.height))+L" DIP   ·   R "+
            std::to_wstring(int(sh.radius))+L"   ·   "+std::to_wstring(int(dpi*100+.5f))+L"%";
        panel.status(text);
    }
    void openPanel(){
        ShowWindow(panel.hwnd(),SW_SHOWNORMAL);SetForegroundWindow(panel.hwnd());
    }
    void init(){
        preferences();
        WNDCLASSW wc{};wc.lpfnWndProc=proc;wc.hInstance=GetModuleHandleW(nullptr);
        wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.lpszClassName=L"LumaTiles.Lab";
        if(!RegisterClassW(&wc)) throw std::runtime_error("Window class registration failed");
        window=CreateWindowExW(commonEx,wc.lpszClassName,L"LumaTiles   /   光学实验室     ·     拖动玻璃    F1 调参    Q 对照    P 固定按压",
            stageStyle,0,0,100,100,nullptr,nullptr,wc.hInstance,this);
        if(!window) throw std::runtime_error("Window creation failed");
        // Single-letter lab shortcuts must work with an active Chinese IME.
        // The file picker and all other windows keep their own input context.
        ImmAssociateContext(window,nullptr);
        gpu=std::make_unique<Renderer>(window,options.warp);
        if(options.test()){
            RECT rc{0,0,1200,660};
            AdjustWindowRectExForDpi(&rc,stageStyle,FALSE,commonEx,GetDpiForWindow(window));
            SetWindowPos(window,HWND_TOP,70,70,rc.right-rc.left,rc.bottom-rc.top,SWP_SHOWWINDOW|SWP_NOACTIVATE);
            bool trace=options.command==L"--bench-trace";
            runEvidence(*gpu,window,options.out,options.command==L"--bench"||trace,options.command==L"--holdout",trace);
            return;
        }
        if(!panel.create(window,s,change)) throw std::runtime_error("Panel creation failed");
        if(options.command==L"--record") recorder.startAt(options.out);
        if(options.command==L"--wallpaper"||options.command==L"--wall-idle")s.scene=6;
        panel.sync();
        refresh(true);
        if(idleTest()){
            fs::create_directories(options.out);
            SetTimer(window,5,85000,nullptr);
            SetTimer(window,6,5000,nullptr);
        }
        interactive=true;
        if(!idleTest()){
            ShowWindow(panel.hwnd(),SW_SHOWNOACTIVATE);
            SetWindowPos(panel.hwnd(),HWND_TOP,0,0,0,0,SWP_NOACTIVATE|SWP_NOSIZE|SWP_NOMOVE);
        }
    }
    void place(){
        dpi=GetDpiForWindow(window)/96.f;
        monitor=MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST);
        RECT wa=workArea(monitor),pr{};
        int ww=wa.right-wa.left,wh=wa.bottom-wa.top;
        GetWindowRect(panel.hwnd(),&pr);
        int pw=pr.right-pr.left,ph=pr.bottom-pr.top;
        auto sh=shapes[s.shape];
        if(!desktop){
            int cw=std::min(px(840),std::max(px(400),ww-pw-px(54)));
            int ch=std::min({px(540),int(cw*.73),wh-px(80)});
            RECT rc{0,0,cw,ch}; AdjustWindowRectExForDpi(&rc,stageStyle,FALSE,commonEx,GetDpiForWindow(window));
            const int total=rc.right-rc.left+pw+px(14);
            const int x=wa.left+std::max(0,(ww-total)/2);
            const int y=wa.top+(wh-rc.bottom+rc.top)/2;
            SetWindowLongPtrW(window,GWL_STYLE,stageStyle);
            SetWindowLongPtrW(window,GWL_EXSTYLE,commonEx);
            SetWindowPos(window,HWND_NOTOPMOST,x,y,rc.right-rc.left,rc.bottom-rc.top,
                         SWP_FRAMECHANGED|SWP_SHOWWINDOW|SWP_NOACTIVATE);
            SetWindowPos(panel.hwnd(),nullptr,x+total-pw,wa.top+(wh-ph)/2,0,0,SWP_NOACTIVATE|SWP_NOSIZE|SWP_NOZORDER);
        }else{
            int w=px(sh.width+48),h=px(sh.height+48);
            SetWindowLongPtrW(window,GWL_STYLE,WS_POPUP);
            SetWindowLongPtrW(window,GWL_EXSTYLE,commonEx|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE);
            // Only the visible glass and a small shadow margin overlap the work area.
            SetWindowPos(window,s.scene==6?HWND_BOTTOM:HWND_NOTOPMOST,wa.left+(ww-w)/2,wa.bottom-px(12)-px(sh.height+24),
                w,h,SWP_FRAMECHANGED|SWP_SHOWWINDOW|SWP_NOACTIVATE);
            if(appliedScene<0)
                SetWindowPos(panel.hwnd(),nullptr,wa.right-pw-px(16),wa.top+(wh-ph)/2,0,0,SWP_NOACTIVATE|SWP_NOSIZE|SWP_NOZORDER);
        }
        RECT rc{};GetClientRect(window,&rc);width=rc.right;height=rc.bottom;
        pose.x=width*.5f;pose.y=height*.5f;pose.dx=pose.dy=0;
        pose.scale=desktop?dpi:std::min(dpi,float(width)/(sh.width+48));
        pose.motion={};
        gpu->resize(width,height);
    }
    void loadSource(){
        background.stop();scene={};problem.clear();KillTimer(window,4);
        if(desktop){
            if(s.scene==6){
                if(background.wallpaper(gpu->device(),monitor)) ++loads;
                else problem=background.status();
            }else if(s.scene==7 && liveAllowed && !full && !suspended){
                if(background.start(gpu->device(),window,monitor,frameArrived)) SetTimer(window,4,3500,nullptr);
                else problem=background.status();
            }
        }else{
            try{scene.load(gpu->device(),s.scene,width,height,file);}
            catch(const std::exception&){
                if(s.scene<4) throw;
                s.scene=0;panel.sync();problem=L"图片不可用，已返回斜纹";
                scene.load(gpu->device(),0,width,height);
            }
            ++loads;
        }
    }
    void refresh(bool force=false){
        bool switchSource=force || appliedScene!=s.scene;
        bool changeGeometry=force || desktop!=(s.scene>=6) || (s.scene>=6 && (appliedShape!=s.shape||switchSource));
        if(changeGeometry){
            interactive=false;
            cancel();
            edge.stop();background.stop();
            desktop=s.scene>=6; layer=full=raised=suspended=false;
            place();
            if(desktop) {
                recorder.stop();
                edge.start(window,24);
                full=edge.fullscreen();suspended=full||edge.fullyCovered();
                if(full) ShowWindow(window,SW_HIDE);
            }
            interactive=true;
        }else if(appliedShape!=s.shape){
            pose.x=width*.5f;pose.y=height*.5f;
            pose.scale=std::min(dpi,float(width)/(shapes[s.shape].width+48));
            pose.dx=pose.dy=0;
        }
        if(s.scene!=7)liveAllowed=false;
        if(switchSource || changeGeometry) loadSource();
        appliedScene=s.scene;appliedShape=s.shape;
        status();dirty=true;
    }
    void chooseFile(){
        wchar_t filename[32768]{};
        OPENFILENAMEW pick{};pick.lStructSize=sizeof(pick);pick.hwndOwner=panel.hwnd();
        pick.lpstrFilter=L"图片\0*.jpg;*.jpeg;*.png;*.bmp;*.tif;*.webp\0";pick.lpstrFile=filename;
        pick.nMaxFile=32768;pick.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
        if(GetOpenFileNameW(&pick)){
            file=filename;s.scene=5;panel.sync();
            if(appliedScene==5)appliedScene=-1;
            refresh();
        }
    }
    bool inside(POINT p) const {
        auto shape=shapes[s.shape];
        float z=pose.scale*(1+.018f*s.pressure*pose.motion.force.x);
        float dx=std::max(0.f,std::abs(p.x-pose.x)/z-shape.width*.5f+shape.radius);
        float dy=std::max(0.f,std::abs(p.y-pose.y)/z-shape.height*.5f+shape.radius);
        return dx*dx+dy*dy<=shape.radius*shape.radius;
    }
    void endDrag(bool undo){
        if(!drag)return;
        drag=false;
        if(undo){
            if(desktop) SetWindowPos(window,nullptr,saved.x,saved.y,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOZORDER);
            else {pose.x=homeX;pose.y=homeY;}
        }
        if(GetCapture()==window)ReleaseCapture();
        edge.setBusy(false);
        POINT p{};GetCursorPos(&p);ScreenToClient(window,&p);hover=inside(p);
        dirty=true;
    }
    void cancel(){endDrag(true);hover=false;compare=false;dirty=true;}
    void move(POINT p){
        if(drag){
            POINT screen=p;ClientToScreen(window,&screen);
            if(screen.x==last.x && screen.y==last.y) return;
            last=screen;
            if(desktop){
                auto target=MonitorFromPoint(screen,MONITOR_DEFAULTTONEAREST);
                if(target!=monitor){
                    monitor=target;
                    if(s.scene==7){liveAllowed=false;background.stop();problem=L"跨屏已停止采集，请重新启用";}
                    if(s.scene==6)loadSource();
                    status();
                }
                SetWindowPos(window,nullptr,saved.x+screen.x-origin.x,saved.y+screen.y-origin.y,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOZORDER);
            }else{
                auto sh=shapes[s.shape];
                float a=std::min(width*.5f,(sh.width*.5f+8)*pose.scale);
                float b=std::min(height*.5f,(sh.height*.5f+8)*pose.scale);
                pose.x=std::clamp(p.x-grabX,a,width-a);pose.y=std::clamp(p.y-grabY,b,height-b);
                pose.dx=p.x-pose.x;pose.dy=p.y-pose.y;
            }
            dirty=true;
        }else{
            bool current=inside(p);
            if(current!=hover){hover=current;dirty=true;}
            if(current){
                TRACKMOUSEEVENT t{sizeof(t),TME_LEAVE,window,0};TrackMouseEvent(&t);
                if(!s.hold && (pose.dx!=p.x-pose.x || pose.dy!=p.y-pose.y)){
                    pose.dx=p.x-pose.x;pose.dy=p.y-pose.y;dirty=true;
                }
            }
        }
    }
    void policy(){
        bool next=edge.raised(), hide=edge.fullscreen();
        if(full!=hide){
            full=hide;dirty=true;
            if(full){
                cancel();s.hold=false;panel.sync();
                ShowWindow(window,SW_HIDE);
            }else ShowWindow(window,SW_SHOWNOACTIVATE);
        }
        if(next!=raised){
            raised=next;dirty=true;
            if(raised && !layer){
                layer=true;
                SetWindowPos(window,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
                status();
            }
        }
        bool pause=full || (edge.fullyCovered() && !layer);
        if(pause!=suspended){
            suspended=pause;
            if(s.scene==7 && liveAllowed){
                if(pause){
                    background.stop();KillTimer(window,4);problem=L"遮挡或全屏 · 采集已暂停";
                }else loadSource();
                status();dirty=true;
            }
        }
    }
    void report(const wchar_t* name){
        std::ofstream out(options.out/name);
        out<<"pid "<<GetCurrentProcessId()<<"\nframes "<<gpu->frames<<"\nmesh_uploads "<<gpu->uploads<<"\ntexture_uploads "<<loads
           <<"\nlocal_bytes "<<gpu->videoBytes(DXGI_MEMORY_SEGMENT_GROUP_LOCAL)
           <<"\nnonlocal_bytes "<<gpu->videoBytes(DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL)
           <<"\ncovered "<<edge.covered()<<"\nfully_covered "<<edge.fullyCovered()<<"\nedge_listening "<<edge.listening()
           <<"\nwallpaper "<<(background.view()!=nullptr)<<"\nLUID "<<std::hex<<std::setfill('0')<<std::setw(8)
           <<gpu->luid.HighPart<<":"<<std::setw(8)<<gpu->luid.LowPart<<'\n';
    }
    void paint(){
        dirty=false;
        auto now=Clock::now();
        float dt=std::clamp(std::chrono::duration<float>(now-previous).count(),.0001f,animating?.05f:.008f);
        previous=now;
        animating=pose.motion.tick(dt,s.response,drag||s.hold,hover||s.hold||drag,raised,reduce);
        if(!raised && layer && pose.motion.lift.x==0){
            layer=false;
            SetWindowPos(window,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
            status();
        }
        RECT src{0,0,int(width),int(height)};
        auto texture=scene.texture.Get();
        if(desktop){
            POINT o{};ClientToScreen(window,&o);src=background.bounds();OffsetRect(&src,-o.x,-o.y);
            texture=background.view();
            if(layer && s.scene==6)texture=nullptr;
            pose.y=height*.5f-12*dpi*pose.motion.lift.x;
        }
        auto f=pose.snapshot(s,width,height,src,desktop,!texture);
        if(compare)f.strength=0;
        gpu->draw(f,shapes[s.shape],texture);
        if(recorder)recorder.frame(*gpu,f);
        gpu->present();
        if(idleTest() && gpu->frames==1) report(L"first.txt");
    }
    void loop(){
        int failures=0;
        while(!closing){
            MSG m{};
            for(int count=0;count<96 && PeekMessageW(&m,nullptr,0,0,PM_REMOVE);count++){
                if(m.message==WM_QUIT){closing=true;break;}
                TranslateMessage(&m); DispatchMessageW(&m);
                if(closing)break;
            }
            if(closing) break;
            bool draw=(dirty||animating)&&!full&&!IsIconic(window);
            HANDLE signal=gpu->ready();
            DWORD result=MsgWaitForMultipleObjectsEx(draw?1:0,&signal,draw?3000:INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
            if(result==WAIT_FAILED) throw std::runtime_error("Frame wait failed");
            if(draw && (result==WAIT_OBJECT_0 || result==WAIT_TIMEOUT)){
                try{
                    if(result==WAIT_TIMEOUT) throw std::runtime_error("GPU timeout");
                    paint();failures=0;
                }catch(...){
                    if(failures++ || (result!=WAIT_TIMEOUT && SUCCEEDED(gpu->device()->GetDeviceRemovedReason())))throw;
                    interactive=false;edge.stop();background.stop();scene={};gpu.reset();
                    gpu=std::make_unique<Renderer>(window,options.warp);
                    if(s.scene==7){s.scene=8;panel.sync();}
                    refresh(true);
                }
            }
        }
    }
    LRESULT handle(UINT msg,WPARAM wp,LPARAM lp){
        if(msg==WM_ERASEBKGND)return 1;
        if(msg==WM_CLOSE){
            closing=true;if(options.test()) PostQuitMessage(0);return 0;
        }
        if(!interactive)return DefWindowProcW(window,msg,wp,lp);
        if(desktop && edge.message(msg,wp,lp))policy();
        POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        switch(msg){
        case WM_NCHITTEST:
            if(desktop){ScreenToClient(window,&p);return inside(p)?HTCLIENT:HTTRANSPARENT;}
            break;
        case WM_MOUSEACTIVATE: if(desktop)return MA_NOACTIVATE;break;
        case WM_SETCURSOR:
            if(LOWORD(lp)==HTCLIENT){
                GetCursorPos(&p);ScreenToClient(window,&p);
                SetCursor(LoadCursorW(nullptr,drag?IDC_SIZEALL:inside(p)?IDC_HAND:IDC_ARROW));return TRUE;
            }break;
        case WM_PAINT:{
            PAINTSTRUCT ps{};BeginPaint(window,&ps);EndPaint(window,&ps);return 0;}
        case WM_RBUTTONUP: openPanel();return 0;
        case WM_MOUSEMOVE: move(p);return 0;
        case WM_MOUSELEAVE: if(hover){hover=false;dirty=true;}return 0;
        case WM_LBUTTONDOWN:
            if(inside(p)){
                drag=hover=dirty=true;
                edge.setBusy(true);
                SetCapture(window);
                grabX=pose.dx=p.x-pose.x;grabY=pose.dy=p.y-pose.y;
                origin=p;ClientToScreen(window,&origin);last=origin;
                RECT rc{};GetWindowRect(window,&rc);saved={rc.left,rc.top};
                homeX=pose.x;homeY=pose.y;
            }return 0;
        case WM_LBUTTONUP: if(drag){move(p);endDrag(false);}return 0;
        case WM_KILLFOCUS: case WM_CANCELMODE: cancel();return 0;
        case WM_CAPTURECHANGED: if(drag)cancel();return 0;
        case WM_KEYUP: if(wp=='Q' && compare){compare=false;dirty=true;}return 0;
        case WM_KEYDOWN:
            if(lp&(1LL<<30))break;
            if(wp==VK_ESCAPE){cancel();s.hold=false;}
            else if(wp=='Q')compare=true;
            else if(wp=='P')s.hold=!s.hold;
            else if(wp=='D')s.view=(s.view+1)%3;
            else if(wp=='C')s.dispersion=!s.dispersion;
            else if(wp=='R'){pose.x=width*.5f;pose.y=height*.5f;s.hold=false;}
            else if(wp==VK_F1){openPanel();return 0;}
            else if(wp>='1' && wp<='3')s.applyPreset(int(wp-'1'));
            else break;
            dirty=true;panel.sync();return 0;
        case change:
            if(wp==1){chooseFile();return 0;}
            if(s.scene==7 && appliedScene!=7)liveAllowed=true;
            refresh();return 0;
        case frameArrived:
            if(background.live() && background.poll(gpu->device(),gpu->context())){
                if(background.view()){KillTimer(window,4);++loads;}
                if(!background.live()) liveAllowed=false;
                status();dirty=true;
            }return 0;
        case WM_SETTINGCHANGE:
            preferences();
            if(s.scene==6 && wp==SPI_SETDESKWALLPAPER){loadSource();dirty=true;status();}
            if(wp==SPI_SETWORKAREA) SetTimer(window,3,140,nullptr);
            break;
        case WM_DPICHANGED: case WM_DISPLAYCHANGE:
            SetTimer(window,3,140,nullptr);break;
        case WM_TIMER:
            if(wp==3 && !drag){KillTimer(window,3);refresh(true);}
            if(wp==4){
                KillTimer(window,4);
                if(background.live() && !background.view()){
                    background.stop();liveAllowed=false;problem=L"采集超时 · 已停止";status();dirty=true;
                }
            }
            if(wp==5 && idleTest()){report(L"end.txt");closing=true;}
            if(wp==6 && idleTest()){KillTimer(window,6);report(L"stable.txt");}
            break;
        case WM_SIZE: if(wp!=SIZE_MINIMIZED) dirty=true;break;
        }
        return DefWindowProcW(window,msg,wp,lp);
    }
    static LRESULT CALLBACK proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
        App* app=reinterpret_cast<App*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(msg==WM_NCCREATE){
            app=static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,LONG_PTR(app));app->window=hwnd;
        }
        if(!app)return DefWindowProcW(hwnd,msg,wp,lp);
        try{return app->handle(msg,wp,lp);}
        catch(const std::exception& e){
            app->closing=true;app->interactive=false;
            MessageBoxA(hwnd,e.what(),"LumaTiles",MB_ICONERROR);return 0;
        }
    }
    ~App(){
        interactive=false;edge.stop();background.stop();recorder.stop();
        if(panel.hwnd())DestroyWindow(panel.hwnd());
        gpu.reset();
        if(window) DestroyWindow(window);
    }
};
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
    using namespace luma;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if(FAILED(RoInitialize(RO_INIT_SINGLETHREADED)))return 1;
    int code=0;
    {
        App app;
        try{app.init();if(!app.options.test())app.loop();}
        catch(const std::exception& e){
            if(!app.options.out.empty()) {
                std::error_code ec;
                fs::create_directories(app.options.out,ec);
                std::ofstream(app.options.out/L"failure.txt")<<e.what();
            }else MessageBoxA(nullptr,e.what(),"LumaTiles",MB_ICONERROR);
            code=2;
        }
    }
    RoUninitialize();
    return code;
}

// Explicit, local README capture. Read only the selected rectangle from the
// live desktop. Never synthesize a background or capture the whole monitor.
#include "DockShell.h"
#include "widgets/Storage.h"
#include "widgets/Layout.h"
#include <commctrl.h>
#include <oleacc.h>
#include <dwmapi.h>
#include <shellscalingapi.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <cstdio>
#include <stdexcept>

namespace {
namespace fs=std::filesystem;
using Microsoft::WRL::ComPtr;
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
DWORD pidOf(HWND w){DWORD pid{};GetWindowThreadProcessId(w,&pid);return pid;}
bool isClass(HWND w,PCWSTR s){
    wchar_t cls[128]{};
    return GetClassNameW(w,cls,128)&&!wcscmp(cls,s);
}
struct Area {
    DWORD child{},shell=pidOf(GetShellWindow());
    HWND list{};
    std::vector<RECT> blocked,cards;
    static BOOL CALLBACK visit(HWND w,LPARAM lp){
        auto& a=*reinterpret_cast<Area*>(lp);
        if(!IsWindowVisible(w)||IsIconic(w))return TRUE;
        DWORD cloak{};
        if(SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloak,sizeof(cloak)))&&cloak)return TRUE;
        if(pidOf(w)==a.shell && (isClass(w,L"Progman")||isClass(w,L"WorkerW"))){
            if(auto view=FindWindowExW(w,nullptr,L"SHELLDLL_DefView",nullptr))
                a.list=FindWindowExW(view,nullptr,L"SysListView32",nullptr);
            return TRUE;
        }
        RECT r{};
        if(!GetWindowRect(w,&r))return FALSE;
        if(IsRectEmpty(&r))return TRUE;
        // Some overlays keep transparent, display-sized input surfaces even
        // while idle. Require an unobstructed hit test below as well.
        if(!a.child||pidOf(w)!=a.child){
            const auto ex=GetWindowLongPtrW(w,GWL_EXSTYLE);
            BYTE alpha=255;DWORD flags{};
            if(GetLayeredWindowAttributes(w,nullptr,&alpha,&flags)&&(flags&LWA_ALPHA)&&!alpha)
                return TRUE;
            constexpr auto overlay=WS_EX_TRANSPARENT|WS_EX_LAYERED|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE;
            if((ex&overlay)==overlay && r.right-r.left>=GetSystemMetrics(SM_CXSCREEN) &&
               r.bottom-r.top>=GetSystemMetrics(SM_CYSCREEN))return TRUE;
        }
        if(a.child && pidOf(w)==a.child && isClass(w,L"LumaWidgets.Card")){
            if(GetPropW(w,L"GlassPreset"))a.cards.push_back(r);
        }else{
            InflateRect(&r,24,24);
            a.blocked.push_back(r);
        }
        return TRUE;
    }
    explicit Area(DWORD pid=0):child(pid){
        check(shell && EnumWindows(visit,LPARAM(this)),"desktop changed during inspection");
        check(list && pidOf(list)==shell,"cannot verify desktop icon layer");
        if(!IsWindowVisible(list))return;
        DWORD_PTR count{};
        check(SendMessageTimeoutW(list,LVM_GETITEMCOUNT,0,0,SMTO_ABORTIFHUNG,2000,&count)!=0,
              "desktop icons unavailable");
        if(!count)return;
        ComPtr<IAccessible> icons;
        check(SUCCEEDED(AccessibleObjectFromWindow(list,DWORD(OBJID_CLIENT),IID_PPV_ARGS(&icons))),
              "desktop accessibility unavailable");
        long children{};
        check(SUCCEEDED(icons->get_accChildCount(&children))&&DWORD_PTR(children)==count,
              "desktop icons changed");
        for(long i=1;i<=children;++i){
            VARIANT id{};id.vt=VT_I4;id.lVal=i;
            long x{},y{},w{},h{};
            check(icons->accLocation(&x,&y,&w,&h,id)==S_OK&&w>0&&h>0,
                  "cannot locate desktop icon");
            blocked.push_back({x-12,y-12,x+w+12,y+h+12});
        }
    }
    bool free(RECT region)const{
        RECT intersection{};
        for(const auto& r:blocked)if(IntersectRect(&intersection,&region,&r))return false;
        for(long y=region.top+1;y<region.bottom;y+=24)for(long x=region.left+1;x<region.right;x+=24){
            auto hit=WindowFromPoint({x,y});
            if(child&&pidOf(hit)==child&&isClass(hit,L"LumaWidgets.Card"))continue;
            auto root=GetAncestor(hit,GA_ROOT);
            if(pidOf(root)!=shell||(!isClass(root,L"Progman")&&!isClass(root,L"WorkerW")))return false;
        }
        return true;
    }
    void validate(RECT region)const{
        check(cards.size()==4 && free(region),"desktop obscured or cards missing");
        for(const auto& r:cards){
            RECT intersection{};
            check(IntersectRect(&intersection,&region,&r)&&EqualRect(&r,&intersection),
                  "widget moved outside capture");
        }
    }
};

RECT arrange(widgets::State& state){
    auto m=MonitorFromPoint({},MONITOR_DEFAULTTOPRIMARY);
    MONITORINFOEXW info{};info.cbSize=sizeof(info);
    UINT dpi{},other{};
    check(GetMonitorInfoW(m,&info)&&SUCCEEDED(GetDpiForMonitor(m,MDT_EFFECTIVE_DPI,&dpi,&other)),
          "primary display unavailable");
    const auto& work=info.rcWork;
    Area space;
    for(bool compact:{false,true})for(int zoom:{120,100,85,75}){
        auto large=widgets::measure(work,dpi,zoom,2,false);
        auto square=widgets::measure(work,dpi,zoom,0,false);
        int step=large.w-square.w, pad=large.pad+6;
        int width=large.w+2*pad+(compact?0:step);
        int height=square.h+step*(compact?2:1)+2*pad;
        for(int y=work.top;y+height<=work.bottom;y+=12){
            for(int x=work.right-width;x>=work.left;x-=12){
                RECT crop{x,y,x+width,y+height};
                if(!space.free(crop))continue;
                int left=x+pad,top=y+pad;
                std::array<POINT,4> origins{{
                    {left,top},{left+(compact?1:2)*step,top+(compact?0:step)},
                    {left+(compact?0:1)*step,top+(compact?step:0)},
                    {left,top+step*(compact?2:1)}}};
                for(int i=0;i<4;++i)
                    (i<2?square:large).remember(origins[i],state.slots[i],info.szDevice);
                state.zoom=zoom;
                return crop;
            }
        }
    }
    throw std::runtime_error("no clean wallpaper area; expose desktop before running");
}

struct Preview {
    PROCESS_INFORMATION p{};
    HWND root{};
    ~Preview(){
        if(!p.hProcess)return;
        if(root&&pidOf(root)==p.dwProcessId)PostMessageW(root,WM_CLOSE,0,0);
        WaitForSingleObject(p.hProcess,5000);
        CloseHandle(p.hProcess);
    }
    void start(const fs::path& exe,const fs::path& data){
        std::wstring command=L"\""+exe.wstring()+L"\" --data-dir=\""+data.wstring()+L"\" --test --preview";
        STARTUPINFOW si{};si.cb=sizeof(si);
        check(CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,
                             exe.parent_path().c_str(),&si,&p)!=FALSE,"preview launch failed");
        CloseHandle(p.hThread);
        for(int n=0;n<100;++n){
            check(WaitForSingleObject(p.hProcess,100)==WAIT_TIMEOUT,"preview exited");
            if(!root){
                HWND w{};
                while((w=FindWindowExW(nullptr,w,L"LumaDock.Window",nullptr)))
                    if(pidOf(w)==p.dwProcessId){root=w;break;}
            }
            if(root&&Area(p.dwProcessId).cards.size()==4){Sleep(1700);return;}
        }
        throw std::runtime_error("preview did not render");
    }
};
void capture(RECT r,DWORD child,const fs::path& file){
    int w=r.right-r.left,h=r.bottom-r.top;
    DwmFlush();
    Area(child).validate(r);
    HDC desktop=GetDC(nullptr);
    check(desktop!=nullptr,"screen DC unavailable");
    HDC dc=CreateCompatibleDC(desktop);
    HBITMAP bitmap=CreateCompatibleBitmap(desktop,w,h);
    auto old=SelectObject(dc,bitmap);
    bool copied=old && BitBlt(dc,0,0,w,h,desktop,r.left,r.top,SRCCOPY|CAPTUREBLT);
    if(old)SelectObject(dc,old);
    DeleteDC(dc);ReleaseDC(nullptr,desktop);
    struct BitmapGuard{HBITMAP b;~BitmapGuard(){DeleteObject(b);}} guard{bitmap};
    check(copied,"desktop copy failed");
    Area(child).validate(r);
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmap> pixels;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    check(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))&&
          SUCCEEDED(factory->CreateBitmapFromHBITMAP(bitmap,nullptr,WICBitmapIgnoreAlpha,&pixels))&&
          SUCCEEDED(factory->CreateStream(&stream))&&SUCCEEDED(stream->InitializeFromFilename(file.c_str(),GENERIC_WRITE))&&
          SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder))&&
          SUCCEEDED(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache))&&
          SUCCEEDED(encoder->CreateNewFrame(&frame,nullptr))&&SUCCEEDED(frame->Initialize(nullptr))&&
          SUCCEEDED(frame->WriteSource(pixels.Get(),nullptr))&&SUCCEEDED(frame->Commit())&&
          SUCCEEDED(encoder->Commit()),"PNG encoding failed");
    std::printf("Live desktop crop %ld,%ld %dx%d, four widgets, sample tasks and weather\n",r.left,r.top,w,h);
}
}
int wmain(int argc,wchar_t** argv){
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if(FAILED(OleInitialize(nullptr)))return 2;
    int result=1;
    try{
        check(argc==3,"desktop_shot.exe dist\\LumaTiles.exe qa\\new-folder");
        fs::path exe=fs::absolute(argv[1]),out=fs::absolute(argv[2]),data=out/L"data";
        check(fs::is_regular_file(exe)&&!_wcsicmp(exe.filename().c_str(),L"LumaTiles.exe"),"expected LumaTiles.exe");
        widgets::State state;
        state.slots[int(widgets::Kind::Music)].visible=false; // Keep the four-card README layout.
        state.tasks={{L"给绿萝浇水"},{L"整理旅行照片"},{L"傍晚去湖边散步"},{L"买一束鲜花",true}};
        RECT crop=arrange(state);
        dock::Config config;config.hidden=true;
        check(fs::create_directories(out)&&fs::create_directory(data)&&widgets::saveState(data,state)
              &&dock::save(data.wstring(),config),"use a new writable output directory");
        Preview preview;
        preview.start(exe,data);
        capture(crop,preview.p.dwProcessId,out/L"desktop.png");
        result=0;
    }catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());}
    OleUninitialize();
    return result;
}

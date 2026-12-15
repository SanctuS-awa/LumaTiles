// QA-only, invoked explicitly with a test binary and an unused output directory.
// Each capture item is made from one verified child HWND. Never bind a monitor,
// read a desktop DC or capture unrelated windows. PNGs are labelled composites.
#include "Backdrop.h"
#include "DockShell.h"
#include "widgets/Storage.h"
#include <algorithm>
#include <dwmapi.h>
#include <wincodec.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using Microsoft::WRL::ComPtr;
using winrt::check_hresult;
using namespace winrt::Windows::Graphics::Capture;
namespace directx=winrt::Windows::Graphics::DirectX;
namespace fs=std::filesystem;
using SurfaceAccess=::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess;
using Pixel=std::uint32_t;
void expect(bool ok,const char* problem){if(!ok) throw std::runtime_error(problem);}
int width(RECT r){return r.right-r.left;}
int height(RECT r){return r.bottom-r.top;}

struct Image {
    RECT box{};
    std::vector<Pixel> pixels;
    explicit Image(RECT r) : box(r),pixels(size_t(width(r))*height(r)) {}
    Pixel* line(int y){return pixels.data()+size_t(y-box.top)*width(box);}
    void compose(const Image& src){
        RECT clip;
        if(!IntersectRect(&clip,&box,&src.box)) return;
        for(int y=clip.top;y<clip.bottom;++y){
            auto d=line(y)+(clip.left-box.left);
            auto s=src.pixels.data()+size_t(y-src.box.top)*width(src.box)+(clip.left-src.box.left);
            for(int i=0;i<width(clip);++i){
                const Pixel a=s[i]>>24;
                if(a==0) continue;
                Pixel out=0xff000000u;
                for(int shift=0;shift<24;shift+=8){
                    Pixel f=(s[i]>>shift)&255u,b=(d[i]>>shift)&255u;
                    out|=std::min(255u,f+(b*(255u-a)+127u)/255u)<<shift;
                }
                d[i]=out;
            }
        }
    }
    void png(const fs::path& file,RECT wanted){
        RECT clipped;
        expect(IntersectRect(&clipped,&box,&wanted)!=FALSE,"empty PNG");
        ComPtr<IWICImagingFactory> wic;
        check_hresult(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&wic)));
        ComPtr<IWICStream> stream;
        check_hresult(wic->CreateStream(&stream));
        check_hresult(stream->InitializeFromFilename(file.c_str(),GENERIC_WRITE));
        ComPtr<IWICBitmapEncoder> encoder;
        check_hresult(wic->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder));
        check_hresult(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache));
        ComPtr<IWICBitmapFrameEncode> frame;
        check_hresult(encoder->CreateNewFrame(&frame,nullptr));
        check_hresult(frame->Initialize(nullptr));
        const UINT w=width(clipped),h=height(clipped);
        check_hresult(frame->SetSize(w,h));
        GUID format=GUID_WICPixelFormat32bppBGRA;
        check_hresult(frame->SetPixelFormat(&format));
        expect(IsEqualGUID(format,GUID_WICPixelFormat32bppBGRA),"PNG format");
        for(int y=clipped.top;y<clipped.bottom;++y){
            auto* src=line(y)+(clipped.left-box.left);
            check_hresult(frame->WritePixels(1,w*4,w*4,reinterpret_cast<BYTE*>(src)));
        }
        check_hresult(frame->Commit());
        check_hresult(encoder->Commit());
    }
};

struct Card { HWND hwnd{}; RECT box{}; bool isDock=false; };
bool ownWindow(HWND hwnd,DWORD child,bool isDock=false){
    DWORD pid=0;
    wchar_t cls[64]{};
    return GetWindowThreadProcessId(hwnd,&pid) && pid==child &&
           GetClassNameW(hwnd,cls,64) &&
           wcscmp(cls,isDock ? L"LumaDock.Window" : L"LumaWidgets.Card")==0;
}
struct Child {
    PROCESS_INFORMATION process{};
    static constexpr std::array<PCWSTR,4> titles{
        L"LumaWidgets.Clock",L"LumaWidgets.Calendar",L"LumaWidgets.Tasks",L"LumaWidgets.Weather"};
    std::array<Card,titles.size()> cards{};
    HWND dockWindow{};
    HWND findDock() const {
        HWND w=nullptr;
        while((w=FindWindowExW(nullptr,w,L"LumaDock.Window",nullptr))!=nullptr)
            if(ownWindow(w,process.dwProcessId,true)) return w;
        return nullptr;
    }
    static BOOL CALLBACK visit(HWND hwnd,LPARAM cookie){
        auto& app=*reinterpret_cast<Child*>(cookie);
        if(!ownWindow(hwnd,app.process.dwProcessId) || !IsWindowVisible(hwnd)) return TRUE;
        // Width and Z order cannot distinguish reminders from the weather card.
        wchar_t caption[128]{};
        if(!GetWindowTextW(hwnd,caption,128))return TRUE;
        RECT r{};
        if(GetWindowRect(hwnd,&r) && !IsRectEmpty(&r)){
            for(size_t i=0;i<titles.size();++i)if(!wcscmp(caption,titles[i])){
                app.cards[i]={hwnd,r};
                break;
            }
        }
        return TRUE;
    }
    void start(const fs::path& exe,const fs::path& dir){
        std::wstring cmd=L"\""+exe.wstring()+L"\" --data-dir=\""+dir.wstring()+L"\" --test --preview";
        STARTUPINFOW si{};
        si.cb=sizeof(si);
        expect(CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,FALSE,0,nullptr,
                               exe.parent_path().c_str(),&si,&process)!=FALSE,"child launch");
        CloseHandle(process.hThread);
        std::printf("LumaTiles test pid=%lu\n",process.dwProcessId);
        for(int i=0;i<160;++i){
            expect(WaitForSingleObject(process.hProcess,75)==WAIT_TIMEOUT,"child exited before ready");
            cards={};
            dockWindow=findDock();
            EnumWindows(visit,reinterpret_cast<LPARAM>(this));
            if(std::any_of(cards.begin(),cards.end(),[](const Card& c){return !c.hwnd;}))continue;
            if(!dockWindow && i<20) continue;
            if(width(cards[0].box)!=width(cards[1].box) ||
               width(cards[0].box)>=width(cards[2].box)) continue;
            if(cards[0].box.left>=cards[1].box.left || cards[0].box.top>=cards[2].box.top) continue;
            if(width(cards[3].box)!=width(cards[2].box) ||
               height(cards[3].box)!=height(cards[2].box))continue;
            for(auto& card:cards) std::printf("HWND %p at %ld,%ld size %dx%d\n",
                 static_cast<void*>(card.hwnd),card.box.left,card.box.top,width(card.box),height(card.box));
            return;
        }
        throw std::runtime_error("four preview widgets did not appear in the expected layout");
    }
    void validate(const Card& c) const {
        RECT current{};
        expect(WaitForSingleObject(process.hProcess,0)==WAIT_TIMEOUT &&
               ownWindow(c.hwnd,process.dwProcessId,c.isDock) && IsWindowVisible(c.hwnd) &&
               GetWindowRect(c.hwnd,&current) && EqualRect(&current,&c.box),
               "preview window moved or closed");
    }
    void send(int index,UINT msg,WPARAM w,LPARAM l){
        const auto& card=cards.at(index);
        validate(card);
        DWORD_PTR result{};
        expect(SendMessageTimeoutW(card.hwnd,msg,w,l,SMTO_ABORTIFHUNG|SMTO_BLOCK,
                                  2500,&result)!=0,"preview command failed");
    }
    void close(){
        if(!process.hProcess) return;
        if(WaitForSingleObject(process.hProcess,0)==WAIT_TIMEOUT){
            if(HWND root=findDock()) PostMessageW(root,WM_CLOSE,0,0);
            else for(const auto& c:cards) if(ownWindow(c.hwnd,process.dwProcessId)){
                PostMessageW(c.hwnd,WM_CLOSE,0,0);
                break;
            }
        }
        bool finished=WaitForSingleObject(process.hProcess,5000)==WAIT_OBJECT_0;
        if(!finished){
            // Only this throwaway test instance, never an existing app instance.
            TerminateProcess(process.hProcess,2);
            WaitForSingleObject(process.hProcess,1000);
        }
        CloseHandle(process.hProcess);
        process.hProcess=nullptr;
        expect(finished,"preview did not exit normally");
    }
    ~Child(){try {close();}catch(...) {}}
};

struct Capture {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    directx::Direct3D11::IDirect3DDevice wrapped{nullptr};
    Capture(){
        expect(GraphicsCaptureSession::IsSupported(),"window capture unavailable");
        check_hresult(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context));
        ComPtr<IDXGIDevice> dx;
        check_hresult(device.As(&dx));
        winrt::com_ptr<::IInspectable> inspect;
        check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dx.Get(),inspect.put()));
        wrapped=inspect.as<directx::Direct3D11::IDirect3DDevice>();
    }
    Image read(ID3D11Texture2D* resource,RECT box){
        D3D11_TEXTURE2D_DESC source{};
        resource->GetDesc(&source);
        expect(source.Format==DXGI_FORMAT_B8G8R8A8_UNORM &&
               int(source.Width)>=width(box) && int(source.Height)>=height(box),"unexpected texture");
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=width(box); desc.Height=height(box);
        desc.MipLevels=1; desc.ArraySize=1; desc.SampleDesc.Count=1;
        desc.Usage=D3D11_USAGE_STAGING; desc.Format=source.Format;
        desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging;
        check_hresult(device->CreateTexture2D(&desc,nullptr,&staging));
        D3D11_BOX crop{0,0,0,desc.Width,desc.Height,1};
        context->CopySubresourceRegion(staging.Get(),0,0,0,0,resource,0,&crop);
        Image result(box);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check_hresult(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped));
        for(int y=0;y<height(box);++y){
            std::memcpy(result.line(box.top+y),static_cast<BYTE*>(mapped.pData)+size_t(y)*mapped.RowPitch,
                        width(box)*4);
        }
        context->Unmap(staging.Get(),0);
        return result;
    }
    Image wallpaper(HMONITOR monitor){
        luma::Backdrop backing;
        expect(backing.wallpaper(device.Get(),monitor,true),"isolated wallpaper unavailable");
        std::wcout<<L"Backdrop: "<<backing.status()<<L'\n';
        ComPtr<ID3D11Resource> src;
        backing.view()->GetResource(&src);
        ComPtr<ID3D11Texture2D> texture;
        check_hresult(src.As(&texture));
        return read(texture.Get(),backing.bounds());
    }
    Image window(const Child& app,const Card& c,const fs::path& recording={}){
        auto factory=winrt::get_activation_factory<GraphicsCaptureItem,IGraphicsCaptureItemInterop>();
        GraphicsCaptureItem item{nullptr};
        app.validate(c);
        check_hresult(factory->CreateForWindow(c.hwnd,winrt::guid_of<GraphicsCaptureItem>(),winrt::put_abi(item)));
        app.validate(c);
        auto size=item.Size();
        expect(size.Width==width(c.box) && size.Height==height(c.box),"preview size changed");
        auto pool=Direct3D11CaptureFramePool::CreateFreeThreaded(wrapped,
                   directx::DirectXPixelFormat::B8G8R8A8UIntNormalized,2,size);
        auto session=pool.CreateCaptureSession(item);
        session.IsCursorCaptureEnabled(false);
        session.StartCapture();
        std::ofstream raw,log;
        if(!recording.empty()){
            raw.open(recording/L"interaction.bgra",std::ios::binary);
            log.open(recording/L"interaction.csv");
            expect(raw.good()&&log.good(),"recording files");
            log<<"ms,w,h,changed_rgb\n";
        }
        Image previous(c.box);
        const auto start=GetTickCount64();
        unsigned count=0,changed=0;
        while(GetTickCount64()-start<(recording.empty()?2200u:6200u)){
            Sleep(16);
            auto frame=pool.TryGetNextFrame();
            if(!frame) continue;
            app.validate(c);
            expect(frame.ContentSize().Width==size.Width && frame.ContentSize().Height==size.Height,
                   "capture size changed");
            auto access=frame.Surface().as<SurfaceAccess>();
            ComPtr<ID3D11Texture2D> texture;
            check_hresult(access->GetInterface(IID_PPV_ARGS(&texture)));
            auto pixels=read(texture.Get(),c.box);
            frame.Close();
            if((pixels.line(c.box.top+size.Height/2)[size.Width/2]>>24)<200) continue;
            expect((pixels.pixels.front()>>24)<12 && (pixels.pixels.back()>>24)<12,
                   "no isolated alpha channel on preview window");
            if(!recording.empty()){
                // A fixed reminder card. No clock, input, or preset changes,
                // no background composite. Count pixels inside the glass.
                const auto stamp=GetTickCount64()-start;
                const int pad=MulDiv(26,GetDpiForWindow(c.hwnd),96);
                const int sw=width(c.box)&~1,sh=height(c.box)&~1;
                unsigned different=0;
                for(int y=0;y<sh;++y){
                    auto* line=pixels.line(c.box.top+y);
                    auto* old=previous.line(c.box.top+y);
                    if(count && y>pad && y<sh-pad)
                        for(int x=pad;x<sw-pad;++x)
                            different+=((line[x]^old[x])&0x00ffffffu)!=0;
                    raw.write(reinterpret_cast<const char*>(line),sw*sizeof(Pixel));
                }
                if(different>0)++changed;
                log<<stamp<<','<<sw<<','<<sh<<','<<different<<'\n';
                if(count==0)pixels.png(recording/L"first.png",c.box);
                previous=std::move(pixels);++count;
                continue;
            }
            session.Close();
            pool.Close();
            return pixels;
        }
        session.Close();
        pool.Close();
        if(!recording.empty()&&count){
            previous.png(recording/L"last.png",c.box);
            std::printf("Verified test card only: frames=%u changed_interiors=%u\n",count,changed);
            expect(log.good() && raw.good() && changed>=2,"no rendered motion");
            return previous;
        }
        throw std::runtime_error("no rendered frame for preview HWND");
    }
};

// These entries are used only as Shell icon sources. Do not launch anything,
// enumerate existing pins or open the user's normal Dock configuration.
size_t demoPins(const fs::path& data){
    wchar_t windows[MAX_PATH]{},system[MAX_PATH]{},programs[MAX_PATH]{};
    const auto a=GetWindowsDirectoryW(windows,MAX_PATH),b=GetSystemDirectoryW(system,MAX_PATH);
    expect(a && a<MAX_PATH && b && b<MAX_PATH,"Windows application paths");
    dock::Config demo;
    auto add=[&](const std::wstring& path){
        if(demo.paths.size()>=7 || !dock::valid(path)) return false;
        demo.paths.push_back(path);
        return true;
    };
    auto file=[&](const wchar_t* name){ return add((fs::path(system)/name).wstring()); };
    add((fs::path(windows)/L"explorer.exe").wstring());
    auto n=GetEnvironmentVariableW(L"ProgramFiles(x86)",programs,MAX_PATH);
    if(n && n<MAX_PATH)
        add((fs::path(programs)/L"Microsoft/Edge/Application/msedge.exe").make_preferred().wstring());
    add(L"shell:AppsFolder\\Microsoft.Windows.Photos_8wekyb3d8bbwe!App");
    if(!add(L"shell:AppsFolder\\Microsoft.WindowsNotepad_8wekyb3d8bbwe!App")) file(L"notepad.exe");
    if(!add(L"shell:AppsFolder\\Microsoft.Paint_8wekyb3d8bbwe!App")) file(L"mspaint.exe");
    if(!add(L"shell:AppsFolder\\Microsoft.WindowsCalculator_8wekyb3d8bbwe!App")) file(L"calc.exe");
    add(L"shell:AppsFolder\\Microsoft.WindowsStore_8wekyb3d8bbwe!App");
    for(auto name:{L"Taskmgr.exe",L"SnippingTool.exe",L"charmap.exe",L"magnify.exe",L"mstsc.exe"})
        if(demo.paths.size()<7) file(name);
    expect(demo.paths.size()>=5 && dock::save(data.wstring(),demo),"cannot seed demo Dock");
    dock::Config saved;
    expect(dock::load(data.wstring(),saved) && saved.paths==demo.paths,"demo Dock verification");
    return demo.paths.size();
}

// Capture may be refused for a hidden or occluded Dock. Record that limitation
// independently; never substitute a monitor screenshot or fabricated image.
bool addDock(Child& app,Capture& capture,Image& image,HMONITOR monitor,std::ostream& log){
    try {
        Card panel{app.findDock(),{},true};
        expect(panel.hwnd!=nullptr,"LumaDock.Window absent from child");
        log<<"dock_hwnd="<<static_cast<void*>(panel.hwnd)<<'\n';
        expect(GetWindowRect(panel.hwnd,&panel.box) && !IsRectEmpty(&panel.box),
               "Dock geometry unavailable");
        app.validate(panel);
        expect(MonitorFromWindow(panel.hwnd,MONITOR_DEFAULTTONULL)==monitor,
               "Dock on another monitor");
        auto pixels=capture.window(app,panel);
        app.validate(panel);
        image.compose(pixels);
        log<<"dock_rect="<<panel.box.left<<','<<panel.box.top<<','
           <<panel.box.right<<','<<panel.box.bottom<<"\ndock_captured=1\n";
        std::puts("Captured Dock and four widgets in the same process.");
        return true;
    } catch(const winrt::hresult_error& e){
        log<<"dock_hresult="<<e.code().value<<'\n';
        std::fprintf(stderr,"Dock capture unavailable: %08X\n",unsigned(e.code().value));
    } catch(const std::exception& e){
        log<<"dock_error="<<e.what()<<'\n';
        std::fprintf(stderr,"Dock capture unavailable: %s\n",e.what());
    }
    log<<"dock_captured=0\n";
    return false;
}

void run(const fs::path& exe,const fs::path& out,bool record){
    expect(fs::is_regular_file(exe) && _wcsicmp(exe.filename().c_str(),L"LumaTiles.exe")==0,
           "expected LumaTiles.exe");
    fs::create_directories(out);
    expect(fs::is_empty(out),"use a new empty output directory");
    const auto data=out/L"data";
    const auto pinCount=demoPins(data);
    widgets::State state;
    state.slots[int(widgets::Kind::Music)].visible=false; // Four-card wallpaper fixture.
    state.tasks={{L"去花店取一束郁金香"},{L"整理周末拍的照片"},
                 {L"晚饭后去湖边散步"},{L"给咖啡机换滤芯",true}};
    expect(widgets::saveState(data,state),"cannot seed private test state");
    Child app;
    app.start(exe,data);
    std::ofstream log(out/L"proof-status.txt");
    expect(log.good(),"cannot create preview report");
    log<<"pid="<<app.process.dwProcessId<<"\npins="<<pinCount<<"\nwidget_count="<<app.cards.size()
       <<"\nwidget_order=clock,calendar,tasks,weather\nweather=preview_sample\n";
    for(auto& c:app.cards) log<<"widget_hwnd="<<static_cast<void*>(c.hwnd)
        <<" rect="<<c.box.left<<','<<c.box.top<<','<<c.box.right<<','<<c.box.bottom<<'\n';
    Capture capture;
    if(record){
        Sleep(1200);
        capture.window(app,app.cards[2],out);
        app.close();
        return;
    }
    RECT crop=app.cards[0].box;
    auto monitor=MonitorFromWindow(app.cards[0].hwnd,MONITOR_DEFAULTTONULL);
    for(auto& c:app.cards){
        expect(monitor && MonitorFromWindow(c.hwnd,MONITOR_DEFAULTTONULL)==monitor,
               "preview spans displays");
        RECT before=crop;
        UnionRect(&crop,&before,&c.box);
    }
    auto background=capture.wallpaper(monitor);
    auto save=[&](const wchar_t* file,bool full=false){
        Sleep(475);
        DwmFlush();
        Image image=background;
        for(const auto& c:app.cards) image.compose(capture.window(app,c));
        for(const auto& c:app.cards) app.validate(c);
        image.png(out/file,crop);
        if(full){
            image.png(out/L"weather-composite.png",app.cards[3].box);
            const bool dockIncluded=addDock(app,capture,image,monitor,log);
            RECT dockBounds{};
            if(dockIncluded && GetWindowRect(app.findDock(),&dockBounds))
                image.png(out/L"dock-composite.png",dockBounds);
            log<<"full_composite="<<(dockIncluded ? "dock-and-widgets" : "widgets-only")<<std::endl;
            image.png(out/L"full-wallpaper-composite.png",background.box);
        }
    };
    Sleep(500);
    app.send(0,WM_COMMAND,20,0);
    save(L"balanced-composite.png",true);
    app.send(0,WM_COMMAND,21,0);
    save(L"clear-composite.png");
    app.send(0,WM_COMMAND,22,0);
    save(L"thick-composite.png");
    app.send(0,WM_COMMAND,20,0);
    const RECT tasks=app.cards[2].box;
    app.send(2,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(width(tasks)/3,height(tasks)/2));
    save(L"pressed-composite.png");
    app.send(2,WM_CANCELMODE,0,0);
    Sleep(250);
    const RECT clock=app.cards[0].box;
    const LPARAM centre=MAKELPARAM(width(clock)/2,height(clock)/2);
    app.send(0,WM_LBUTTONDOWN,MK_LBUTTON,centre);
    app.send(0,WM_LBUTTONUP,0,centre);
    save(L"digital-composite.png");
    app.close();
    widgets::State after;
    expect(widgets::loadState(data,after) && after.digital && after.inkMode==0 &&
           after.city.empty() && after.slots[3].visible,
           "preview changed city, visibility, clock or ink unexpectedly");
    log<<"clock_and_inkMode_persisted=1\nweather_city_empty=1\n";
    std::puts("Saved HWND-only composites, isolated wallpaper, no desktop capture.");
}
} // namespace

int wmain(int argc,wchar_t** argv){
    const bool record=argc==4 && !wcscmp(argv[3],L"--motion");
    if(argc!=3&&!record){
        std::puts("widgets_proof.exe dist\\LumaTiles.exe qa\\newdir [--motion]");
        return 2;
    }
    try {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        run(fs::absolute(argv[1]),fs::absolute(argv[2]),record);
        winrt::uninit_apartment();
        return 0;
    } catch(const winrt::hresult_error& e){
        std::fwprintf(stderr,L"Proof HRESULT %08X: %ls\n",unsigned(e.code().value),e.message().c_str());
    } catch(const std::exception& e){
        std::fprintf(stderr,"Proof failed: %s\n",e.what());
    }
    return 1;
}

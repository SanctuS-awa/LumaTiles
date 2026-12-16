// Real LumaTiles windows, isolated settings and local weather fixtures. WGC
// only binds to this probe's child HWNDs. No desktop capture or input injection.
#include "../src/widgets/Storage.h"
#include "../src/widgets/Layout.h"
#include "DockShell.h"
#include "WindowCapture.h"
#include <shellscalingapi.h>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
namespace fs=std::filesystem;
using namespace widgets;
using window_probe::Capture;
std::ofstream report;
void note(const std::string& text){
    if(report)report<<text<<std::endl;
    std::cout<<text<<std::endl;
}
void check(bool ok,const std::string& reason){if(!ok)throw std::runtime_error(reason);}
ULONGLONG prop(HWND w,PCWSTR key){return ULONG_PTR(GetPropW(w,key));}

class Child {
    HANDLE process{};
    DWORD pid{};
public:
    Child(const fs::path& exe,const fs::path& dir){
        auto args=L"\""+exe.wstring()+L"\" \"--data-dir="+dir.wstring()+L"\" --test --preview --defer-weather";
        STARTUPINFOW si{};si.cb=sizeof(si);
        PROCESS_INFORMATION pi{};
        check(CreateProcessW(exe.c_str(),args.data(),nullptr,nullptr,FALSE,0,nullptr,
                             exe.parent_path().c_str(),&si,&pi)!=FALSE,"launch preview");
        process=pi.hProcess;pid=pi.dwProcessId;
        CloseHandle(pi.hThread);
        note("Started private LumaTiles PID "+std::to_string(pid));
    }
    Child(const Child&)=delete;
    Child& operator=(const Child&)=delete;
    bool owns(HWND w)const{
        DWORD id{};
        return w&&GetWindowThreadProcessId(w,&id)&&id==pid&&WaitForSingleObject(process,0)==WAIT_TIMEOUT;
    }
    HWND find(PCWSTR cls,PCWSTR title=nullptr)const{
        HWND w{};
        while((w=FindWindowExW(nullptr,w,cls,title)))if(owns(w))return w;
        return nullptr;
    }
    void until(const std::string& reason,auto ready,DWORD timeout=15000)const{
        const auto end=GetTickCount64()+timeout;
        do{
            if(ready())return;
            check(WaitForSingleObject(process,16)==WAIT_TIMEOUT,"unexpected child exit: "+reason);
        }while(GetTickCount64()<end);
        throw std::runtime_error("timeout: "+reason);
    }
    void send(HWND w,UINT message,LPARAM point=0)const{
        DWORD_PTR result{};
        check(owns(w)&&SendMessageTimeoutW(w,message,0,point,SMTO_BLOCK|SMTO_ABORTIFHUNG,3000,&result),
              "send mouse message to private weather card");
    }
    bool close()const{
        auto host=find(L"LumaDock.Window");
        DWORD code{};
        return owns(host)&&PostMessageW(host,WM_CLOSE,0,0)&&WaitForSingleObject(process,8000)==WAIT_OBJECT_0&&
               GetExitCodeProcess(process,&code)&&!code;
    }
    ~Child(){
        if(WaitForSingleObject(process,0)==WAIT_TIMEOUT)close();
        CloseHandle(process);
    }
};

enum class Batch {Wide,Compact,Night,Twilight};
constexpr int storm=5,fog=6,night=7,sunset=8,melt=9;
constexpr const char* names[]={"","sunny","cloudy","rain","snow","storm","fog","moon","sunset","melt"};
struct Tile {
    int fixture{};
    bool compact{};
    RECT expected{};
    int pad{};
    HWND hwnd{};
    std::string name(const std::string& suffix="")const{
        return names[fixture]+suffix+(compact?"-compact":"");
    }
};

// Keep all of each window's transparent margin on the primary display and
// avoid even shadow overlap. Prefer the detailed right side of the wallpaper.
std::vector<Tile> arrange(Batch batch,const fs::path& dir){
    const auto screen=MonitorFromPoint({},MONITOR_DEFAULTTOPRIMARY);
    MONITORINFOEXW mi{};mi.cbSize=sizeof(mi);
    UINT dpi=96,dy=96;
    check(GetMonitorInfoW(screen,&mi)&&SUCCEEDED(GetDpiForMonitor(screen,MDT_EFFECTIVE_DPI,&dpi,&dy)),
          "primary work area and DPI");
    auto r=mi.rcWork;
    State s;
    s.locked=true;
    for(auto& slot:s.slots)slot.visible=false;
    const bool pair=batch==Batch::Night||batch==Batch::Twilight;
    const int cols=pair?1:2,rows=pair?2:3;
    const int gutter=4;
    std::vector<Tile> tiles;
    for(s.zoom=100;s.zoom>=minZoom;--s.zoom){
        auto l=measure(r,dpi,s,Kind::Weather);
        if(batch==Batch::Compact)l.w=l.h;
        const int pitchX=l.width()+gutter,pitchY=l.height()+gutter;
        const int spare=int(r.bottom-r.top)-rows*pitchY;
        if(spare<0||cols*pitchX>r.right-r.left)continue;
        for(int i=0;i<cols*rows;++i){
            Tile t;
            t.fixture=batch==Batch::Night?night:batch==Batch::Twilight?sunset+i:i+1;
            t.compact=batch==Batch::Compact||(batch==Batch::Night&&i==1);
            t.pad=l.pad;
            if(t.compact)l.w=l.h;
            LONG x=r.right-gutter-(cols-1-i%cols)*pitchX-l.width();
            LONG y=r.top+spare*2/3+(i/cols)*pitchY;
            t.expected={x,y,x+l.width(),y+l.height()};
            Extra e;
            e.kind=Kind::Weather;e.wideCard=!t.compact;
            e.city=L"LumaProof:"+std::to_wstring(t.fixture);
            l.remember({x+l.pad,y+l.pad},e.slot,mi.szDevice);
            s.extras.push_back(e);
            tiles.push_back(t);
        }
        break;
    }
    check(!tiles.empty(),"work area cannot hold non-overlapping weather windows");
    dock::Config config;
    config.hidden=true;
    config.wallpaperMode=2;
    check(saveState(dir,s)&&dock::save(dir.wstring(),config),"seed isolated static-wallpaper preview");
    note("Scene "+dir.filename().string()+" DPI "+std::to_string(dpi)+" zoom "+std::to_string(s.zoom));
    return tiles;
}

void verify(const Child& child,const std::vector<Tile>& tiles){
    std::vector<RECT> previous;
    for(auto& t:tiles){
        RECT actual{},intersection{};
        check(child.owns(t.hwnd)&&IsWindowVisible(t.hwnd)&&GetWindowRect(t.hwnd,&actual)&&
              EqualRect(&actual,&t.expected),t.name()+" moved or resized");
        for(auto& r:previous)check(!IntersectRect(&intersection,&actual,&r),t.name()+" overlaps another window");
        previous.push_back(actual);
        const int kind=t.fixture==night||t.fixture==sunset?1:t.fixture==melt?4:t.fixture;
        check(prop(t.hwnd,L"WeatherKind")==ULONG(kind)&&
              prop(t.hwnd,L"HasWallpaper")&&prop(t.hwnd,L"WeatherTime"),t.name()+" lost scene or wallpaper");
    }
}

struct Sample {
    ULONGLONG frame{},ms{};
    Capture image{};
};
Sample shot(const Child& child,const fs::path& output,const Tile& t,const std::string& suffix=""){
    auto name=t.name(suffix);
    Sample s;
    s.frame=prop(t.hwnd,L"GlassFrame");
    s.ms=prop(t.hwnd,L"WeatherTime")-1;
    s.image=window_probe::capture(child,t.hwnd,output/(name+".png"));
    check(s.image.width==UINT(t.expected.right-t.expected.left)&&
          s.image.height==UINT(t.expected.bottom-t.expected.top),name+" unexpected WGC dimensions");
    note(name+" frame="+std::to_string(s.frame)+" time="+std::to_string(s.ms)+".."+
         std::to_string(prop(t.hwnd,L"WeatherTime")-1)+"ms");
    return s;
}

// Ignore transparent margins, moving highlights on the outline and alpha.
// Distinct times and Present counts alone do not prove visible movement.
void difference(const Tile& t,const Sample& a,const Sample& b,const std::string& tag){
    check(b.frame>a.frame&&b.ms>a.ms,tag+" time or frame counter stalled");
    const auto w=a.image.width,h=a.image.height;
    const UINT inset=UINT(t.pad)+h/16;
    unsigned changed=0,peak=0;
    for(UINT y=inset;y<h-inset;++y)for(UINT x=inset;x<w-inset;++x){
        const auto i=4*(w*y+x);
        unsigned delta=0;
        for(unsigned k=0;k<3;++k)
            delta=std::max(delta,unsigned(std::abs(int(a.image.pixels[i+k])-int(b.image.pixels[i+k]))));
        changed+=delta!=0;
        peak=std::max(peak,delta);
    }
    note(tag+" interior RGB changed pixels="+std::to_string(changed)+" peak="+std::to_string(peak));
    check(changed>=std::max(8u,w*h/10000),tag+" no visible animation");
}

void flash(const Child& child,const fs::path& output,const Tile& t){
    child.until(t.name()+" baseline",[&]{
        auto phase=(prop(t.hwnd,L"WeatherTime")-1)%12000;
        return (phase<1450||phase>5700)&&!prop(t.hwnd,L"WeatherPulse");
    });
    const auto calm=shot(child,output,t,"-calm");
    // The private storm fixture peaks at 3.4 s every 12 s. Allow for WGC
    // startup and check that the capture was bracketed by the actual pulse.
    for(int attempt=0;attempt<2;++attempt){
        child.until(t.name()+" lightning",[&]{
            auto phase=(prop(t.hwnd,L"WeatherTime")-1)%12000;
            return phase>=3220&&phase<=3420&&prop(t.hwnd,L"WeatherPulse");
        });
        const auto bright=shot(child,output,t);
        if(prop(t.hwnd,L"WeatherPulse")){
            difference(t,calm,bright,t.name()+" lightning");
            return;
        }
    }
    throw std::runtime_error(t.name()+" WGC missed lightning");
}

void wipe(const Child& child,const fs::path& output,const Tile& t){
    auto w=t.hwnd;
    child.until(t.name()+" initial condensation",[&]{return !prop(w,L"WeatherWipe");});
    const auto before=shot(child,output,t,"-before");
    const int width=int(t.expected.right-t.expected.left)-2*t.pad;
    const int height=int(t.expected.bottom-t.expected.top)-2*t.pad;
    auto point=[&](int i){
        const double u=double(i)/30;
        return POINT{t.pad+int(width*(.15+.70*u)),t.pad+int(height*(.54+.13*std::sin(7*u)))};
    };
    for(int i=0;i<=30;++i){
        auto p=point(i);
        child.send(w,WM_MOUSEMOVE,MAKELPARAM(p.x,p.y));
        Sleep(16);
    }
    child.send(w,WM_MOUSELEAVE);
    child.until(t.name()+" wipe visible",[&]{return prop(w,L"WeatherWipe")!=0;},1500);
    Sleep(300); // Let the hover response settle before sampling the cleared trail.
    const auto during=shot(child,output,t,"-wipe");
    check(prop(w,L"WeatherWipe")!=0,t.name()+" wipe vanished during capture");
    difference(t,before,during,t.name()+" wipe");
    child.until(t.name()+" recondensation",[&]{return !prop(w,L"WeatherWipe");},9000);
    const auto after=shot(child,output,t,"-restored");
    check(after.ms>=during.ms+1500,t.name()+" wipe cleared prematurely");
    difference(t,during,after,t.name()+" recondensation");
    // Natural mist drifts, so the film need not match the earlier frame
    // exactly. Sample recent stroke centres, away from the pointer endpoint.
    auto error=[&](const Capture& image){
        double total=0;
        int count=0;
        for(int i=12;i<=28;++i){
            const auto p=point(i);
            for(int d=-height/40;d<=height/40;++d){
                auto j=4*(UINT(p.y+d)*image.width+UINT(p.x));
                for(int k=0;k<3;++k){
                    total+=std::abs(int(image.pixels[j+k])-int(before.image.pixels[j+k]));
                    ++count;
                }
            }
        }
        return total/count;
    };
    double cleared=error(during.image),restored=error(after.image);
    note(t.name()+" trail mean RGB distance: cleared="+std::to_string(cleared)+
         " restored="+std::to_string(restored));
    check(restored<cleared,t.name()+" trail did not return toward its pre-wipe appearance");
}

void exercise(const fs::path& exe,const fs::path& output,Batch batch){
    const auto dir=output/(batch==Batch::Wide?"wide":batch==Batch::Compact?"compact":
                           batch==Batch::Night?"night":"twilight");
    auto tiles=arrange(batch,dir);
    Child child(exe,dir);
    for(size_t i=0;i<tiles.size();++i){
        auto& t=tiles[i];
        auto title=L"LumaWidgets.Weather."+std::to_wstring(cardCount+i);
        child.until(t.name()+" window",[&]{
            t.hwnd=child.find(L"LumaWidgets.Card",title.c_str());
            return t.hwnd&&IsWindowVisible(t.hwnd);
        });
        // --preview normally raises its cards. WGC can sample the HWNDs
        // behind other applications without taking the user's focus.
        check(child.owns(t.hwnd)&&SetWindowPos(t.hwnd,HWND_BOTTOM,0,0,0,0,
              SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOSIZE|SWP_ASYNCWINDOWPOS),t.name()+" lower preview");
    }
    for(auto& t:tiles){
        child.until(t.name()+" first Present",[&]{return prop(t.hwnd,L"GlassFrame")!=0;});
        check(prop(t.hwnd,L"GlassMotion")==2,"system motion or transparency disabled");
        child.until(t.name()+" wallpaper and animation clock",[&]{
            return prop(t.hwnd,L"HasWallpaper")&&prop(t.hwnd,L"WeatherTime")>400;
        });
    }
    verify(child,tiles);
    for(auto& t:tiles)if(t.fixture==storm)flash(child,output,t);
    std::vector<Sample> first(tiles.size());
    for(size_t i=0;i<tiles.size();++i)if(tiles[i].fixture!=storm)first[i]=shot(child,output,tiles[i]);
    for(size_t i=0;i<tiles.size();++i){
        auto& t=tiles[i];
        if(t.fixture==storm)continue;
        child.until(t.name()+" clock advances",[&]{
            return prop(t.hwnd,L"GlassFrame")>=first[i].frame+2&&prop(t.hwnd,L"WeatherTime")>first[i].ms+900;
        },5000);
        auto next=shot(child,output,t,"-next");
        difference(t,first[i],next,t.name());
    }
    for(auto& t:tiles)if(t.fixture==fog)wipe(child,output,t);
    verify(child,tiles);
    check(!child.find(L"LumaTiles.Settings"),"unexpected settings activation");
    check(child.close(),"clean preview shutdown");
    note("PASS "+dir.filename().string()+" fixture geometry and animation");
}
}

int wmain(int argc,wchar_t** argv){
    try{
        check(argc==3,"usage: atmosphere_probe.exe <LumaTiles.exe> <new-directory>");
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
        const auto exe=fs::absolute(argv[1]).lexically_normal();
        auto output=fs::absolute(argv[2]).lexically_normal();
        if(output.filename().empty())output=output.parent_path();
        check(fs::is_regular_file(exe)&&!_wcsicmp(exe.filename().c_str(),L"LumaTiles.exe"),"missing LumaTiles.exe");
        check(fs::create_directories(output),"refusing existing test directory");
        report.open(output/L"atmosphere-probe.log");
        check(report.good(),"open probe log");
        for(auto batch:{Batch::Wide,Batch::Compact,Batch::Night,Batch::Twilight})exercise(exe,output,batch);
        note("PASS all weather previews");
        return 0;
    }catch(const winrt::hresult_error& e){
        note("FAIL WGC "+winrt::to_string(e.message()));
    }catch(const std::exception& e){
        note(std::string("FAIL ")+e.what());
    }
    return 1;
}

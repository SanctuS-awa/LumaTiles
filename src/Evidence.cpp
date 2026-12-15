#include "Evidence.h"
#include "Scenes.h"
#include <wincodec.h>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <psapi.h>
#include <dwmapi.h>
namespace luma {
namespace fs=std::filesystem;
using Clock=std::chrono::steady_clock;
void savePng(const fs::path& name,const std::vector<uint32_t>& pixels,unsigned w,unsigned h){
    ComPtr<IWICImagingFactory> factory; check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)));
    ComPtr<IWICStream> stream; check(factory->CreateStream(&stream));
    check(stream->InitializeFromFilename(name.c_str(),GENERIC_WRITE));
    ComPtr<IWICBitmapEncoder> encoder; check(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder));
    check(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache));
    ComPtr<IWICBitmapFrameEncode> frame; check(encoder->CreateNewFrame(&frame,nullptr));
    check(frame->Initialize(nullptr)); check(frame->SetSize(w,h));
    WICPixelFormatGUID fmt=GUID_WICPixelFormat32bppBGRA;
    check(frame->SetPixelFormat(&fmt));
    check(frame->WritePixels(h,w*4,w*h*4,(BYTE*)pixels.data()));
    check(frame->Commit());check(encoder->Commit());
}
void Recorder::startAt(const fs::path& path){
    fs::create_directories(path);
    raw.open(path/L"interaction.bgra",std::ios::binary);
    timeline.open(path/L"interaction.csv");
    timeline<<"ms,w,h,x,y,pressure,hover,contactX,contactY\n";
    start=Clock::now();
}
void Recorder::frame(Renderer& renderer,const Frame& f){
    if(!raw.is_open()) return;
    if(f.scene==0 || (width && (width!=unsigned(f.width)||height!=unsigned(f.height))) || raw.tellp()>3000000000LL){
        stop();return;
    }
    width=unsigned(f.width);height=unsigned(f.height);
    auto pixels=renderer.labPixels();
    timeline<<std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-start).count()
            <<','<<width<<','<<height<<','<<f.cx<<','<<f.cy<<','<<f.pressure<<','<<f.hover<<','<<f.tx<<','<<f.ty<<std::endl;
    raw.write(reinterpret_cast<const char*>(pixels.data()),pixels.size()*4);
}
void Recorder::stop(){raw.close();timeline.close();}

namespace {
bool process(){
    MSG msg{};
    while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){
        if(msg.message==WM_QUIT || msg.message==WM_CLOSE || (msg.message==WM_KEYDOWN && msg.wParam==VK_ESCAPE)) return false;
        TranslateMessage(&msg);DispatchMessageW(&msg);
    }
    return true;
}
void step(Renderer& r){
    if(WaitForSingleObject(r.ready(),2500)!=WAIT_OBJECT_0) throw std::runtime_error("Frame timeout");
}
struct Meter {
    unsigned count=0;
    double value=0;
    void add(unsigned code){ value+=double(code)/(65535.-code);++count; }
    double mean() const {return value/std::max(1u,count);}
};
void measure(const std::vector<uint32_t>& pixels,const Frame& f,std::ofstream& stream,const char* label){
    Meter all,center;
    for(unsigned j=0;j<unsigned(f.height);++j)for(unsigned i=0;i<unsigned(f.width);++i){
        auto pixel=pixels[size_t(j)*unsigned(f.width)+i];
        if((pixel&255)!=255) continue;
        auto value=(pixel>>8)&65535;
        all.add(value);
        if(std::abs(i+.5f-f.cx)<f.w/6 && std::abs(j+.5f-f.cy)<f.h/6) center.add(value);
    }
    stream<<label<<','<<f.w<<','<<f.h<<','<<all.count<<','<<center.count<<','<<all.mean()<<','<<center.mean()<<'\n';
}
}
void runEvidence(Renderer& r,HWND hwnd,const fs::path& path,bool bench,bool holdout,bool trace){
    fs::create_directories(path);
    Settings s;Pose pose;Scene scene;
    RECT client{}; GetClientRect(hwnd,&client);
    unsigned w=client.right,h=client.bottom;
    r.resize(w,h);
    unsigned scenes=0;
    auto load=[&](int id,const std::wstring& file=L""){
        scene.load(r.device(),id,w,h,file);++scenes;
    };
    pose.scale=1.5f;pose.x=w*.5f;pose.y=h*.5f;
    auto draw=[&](){
        Frame f=pose.snapshot(s,w,h,client,false,false);
        r.draw(f,shapes[s.shape],scene.texture.Get());
        return f;
    };
    if(!bench){
        std::ofstream measurements(path/"field.csv");
        measurements<<"name,width_px,height_px,all_samples,center_samples,mean_short_side,center_short_side\n";
        auto shot=[&](const char* name,bool measureField=false){
            if(!process()) throw std::runtime_error("Canceled");
            step(r);draw();savePng(path/(std::string(name)+".png"),r.labPixels(),w,h);r.present();
            if(measureField){
                int previous=s.view;s.view=3;
                step(r);auto f=draw();measure(r.labPixels(),f,measurements,name);r.present();
                s.view=previous;
            }
        };
        if(holdout){
            load(5,photo(35));shot("unseen",true);pose.dx=-205;pose.dy=30;
            pose.motion.force.x=1;shot("unseen-loaded",true);
            return;
        }
        load(0); shot("rest",true);
        s.refraction=false;shot("refraction-off",true);s.refraction=true;
        pose.motion.light.x=1;pose.dx=198;pose.dy=-25;shot("hover");
        pose.motion.force.x=1;pose.dx=pose.dy=0;shot("center-press",true);
        pose.dx=246;pose.dy=-27;shot("offcenter",true);
        s.refraction=false;shot("offcenter-off",true);s.refraction=true;
        s.view=1;shot("normals");s.view=2;shot("rays");s.view=0;
        s.dispersion=true;shot("dispersion");s.dispersion=false;
        pose.motion={};pose.dx=pose.dy=0;
        s.mat.ior=1;s.dispersion=true;shot("index-one",true);s={};
        s.applyPreset(1);shot("clear",true);
        s.applyPreset(2);shot("dense",true);s={};
        for(int index=1;index<4;++index){
            s.shape=index;shot(index==1?"short":index==2?"long":"tile",true);
        }
        s={};pose.scale=1;shot("scale100",true);pose.scale=1.25f;shot("scale125",true);
        pose.scale=2;shot("scale200",true);pose.scale=1.5f;
        load(1);shot("day",true);load(2);shot("night",true);
        s.mat.lightAngle=40;shot("night-40deg",true);s={};
        load(3);shot("grid",true);s.refraction=false;shot("grid-off");s={};
        load(4);shot("landscape",true);s.refraction=false;shot("landscape-off");s={};
        pose.motion.force.x=1;pose.dx=-231;pose.dy=26;shot("landscape-press",true);
        pose.motion={};pose.dx=pose.dy=0;
        load(5,photo(0));shot("bloom-light",true);
        load(5,photo(19));shot("bloom-dark",true);
        s.mat.roughness=.14f;shot("bloom-rough",true);
        return;
    }
    load(0);
    std::ofstream info(path/"environment.txt");
    info<<fs::path(r.adapter()).string()<<"\nLUID "<<std::hex<<std::setfill('0')<<std::setw(8)
        <<r.luid.HighPart<<":"<<std::setw(8)<<r.luid.LowPart<<std::dec<<"\nDPI "<<GetDpiForWindow(hwnd)<<"\n";
    DWM_TIMING_INFO t{}; t.cbSize=sizeof(t);
    if(SUCCEEDED(DwmGetCompositionTimingInfo(nullptr,&t)) && t.rateRefresh.uiDenominator)
        info<<"DWM_Hz "<<double(t.rateRefresh.uiNumerator)/t.rateRefresh.uiDenominator<<'\n';
    info<<"size "<<w<<" x "<<h<<"\n";
    SYSTEM_POWER_STATUS power{};
    if(GetSystemPowerStatus(&power))info<<"ac_line "<<int(power.ACLineStatus)<<'\n';
    auto cpu=[](){
        FILETIME creation{},end{},system{},user{};
        GetProcessTimes(GetCurrentProcess(),&creation,&end,&system,&user);
        auto seconds=[](FILETIME t){return (double(t.dwHighDateTime)*4294967296.+t.dwLowDateTime)*1e-7;};
        return seconds(system)+seconds(user);
    };
    const unsigned period=trace?1u:120u;
    info<<"stats_period "<<period<<'\n';
    double startCpu=cpu(),statsMs=0;
    r.profile();
    std::ofstream csv(path/"present.csv");
    csv<<"index,interval_ms,submit_ms,present_ms,pressure,case,displayCount,refreshCount,syncQpc\n";
    auto ms=[](auto a,auto b){return std::chrono::duration<double,std::milli>(b-a).count();};
    Clock::time_point start{},previous{};
    unsigned count=0;
    for(;;){
        if(!process()) return;
        step(r);
        auto a=Clock::now();
        if(!count) start=previous=a;
        double elapsed=ms(start,a);
        float time=float(elapsed*.001),dt=float(ms(previous,a)*.001);
        if(count==0) {
            draw();r.present();
            info<<"first_frame_including_solve_ms "<<ms(a,Clock::now())<<'\n';
            start=previous=Clock::now();count++;
            continue;
        }
        bool drag=time>=1 && time<31;
        bool pressed=drag || (time>=31 && time<61 && std::fmod(time-31,.54f)<.25f);
        pose.x=w*.5f+(drag?std::sin(time*5)*w*.14f:0.f);
        pose.y=h*.5f+(drag?std::sin(time*7)*h*.24f:0.f);
        pose.dx=drag?110:std::sin(time*7)*220.f;
        pose.dy=drag?16.f:-12.f;
        pose.motion.tick(std::min(dt,.04f),s.response,pressed,true,false,false);
        auto f=draw();auto b=Clock::now();r.present();auto c=Clock::now();
        DXGI_FRAME_STATISTICS stats{};
        if(r.frames%period==0){
            if(!r.statistics(stats)) stats={};
            statsMs+=ms(c,Clock::now());
        }
        csv<<r.frames<<','<<ms(previous,a)<<','<<ms(a,b)<<','<<ms(b,c)<<','<<f.pressure<<','
           <<(time<1?"warmup":drag?"drag":time<61?"press":"hover")<<','
           <<stats.PresentCount<<','<<stats.PresentRefreshCount<<','<<stats.SyncQPCTime.QuadPart<<'\n';
        previous=a;
        if(elapsed>=91000) break;
    }
    info<<"stats_time_ms "<<statsMs<<"\nprocess_cpu_seconds "<<cpu()-startCpu
        <<"\nlogical_processors "<<GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)<<'\n';
    std::ofstream gpu(path/"gpu.csv");gpu<<"index,gpu_ms\n";
    for(auto sample:r.times) gpu<<sample.frame<<','<<sample.gpuMs<<'\n';
    PROCESS_MEMORY_COUNTERS_EX memory{};
    GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),sizeof(memory));
    info<<"frames "<<r.frames<<"\nmesh_uploads "<<r.uploads<<"\ntexture_uploads "<<scenes
        <<"\nworking_set_bytes "<<memory.WorkingSetSize<<"\nprivate_commit_bytes "<<memory.PrivateUsage
        <<"\nlocal_segment_bytes "<<r.videoBytes(DXGI_MEMORY_SEGMENT_GROUP_LOCAL)
        <<"\nnonlocal_segment_bytes "<<r.videoBytes(DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL)<<'\n';
}
}

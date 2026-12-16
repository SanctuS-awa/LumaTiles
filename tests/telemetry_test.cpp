#include "../src/widgets/Telemetry.h"
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace widgets;
using namespace widgets::telemetry_detail;
using namespace std::chrono_literals;

#define VERIFY(expression) do {if(!(expression))throw std::runtime_error(#expression);}while(false)

int main(int argc,char** argv) try {
    VERIFY(busyPercent({5,10,20},{35,50,40})==50);
    VERIFY(busyPercent({0,0,0},{8,8,0})==0);
    VERIFY(busyPercent({0,0,0},{0,8,9})==100);
    VERIFY(busyPercent({0,0,0},{0,0,0})==-1);
    VERIFY(busyPercent({1,9,2},{2,8,2})==-1);
    VERIFY(busyPercent({0,0,0},{4,2,1})==-1);
    const Engine engines[]={
        {L"pid_12_luid_0x0_0x22_phys_0_eng_0_engtype_3D",15.3},
        {L"pid_25_luid_0x0_0x22_phys_0_eng_0_engtype_3D",26.4},
        {L"pid_31_luid_0x0_0x22_phys_0_eng_1_engtype_Copy",29},
        {L"pid_12_luid_0x0_0x44_phys_0_eng_0_engtype_3D",35},
        {L"invalid",90},
        {L"pid_4_luid_0x0_0x22_phys_0_eng_0_engtype_3D",NAN},
    };
    VERIFY(gpuPercent(engines)==42);
    VERIFY(gpuPercent({})==-1);
    const Engine overflow[]={{engines[0].instance,102}};
    VERIFY(gpuPercent(overflow)==100);
    const Engine idle[]={{engines[0].instance,0}};
    VERIFY(gpuPercent(idle)==0);
    using Presence=PowerSample::Presence;
    using Source=PowerSample::Source;
    const auto absent=power(1,128,100,0,false);
    VERIFY(absent.presence==Presence::Absent&&absent.percent<0&&absent.source==Source::Outlet);
    VERIFY(power(255,255,255,0xffffffffu,false)==PowerSample{});
    const auto charging=power(1,9,78,999,false);
    VERIFY(charging.charging&&charging.percent==78&&charging.remainingMinutes<0);
    VERIFY(charging.presence==Presence::Present&&charging.source==Source::Outlet);
    const auto onBattery=power(0,2,14,3601,true);
    VERIFY(onBattery.remainingMinutes==61&&onBattery.saver&&onBattery.source==Source::Battery);
    VERIFY(power(0,255,0,0xffffffffu,false).percent==0);
    VERIFY(power(0,2,0,0xffffffffu,false).remainingMinutes<0);
    VERIFY(power(0,2,0,0,false).remainingMinutes<0);
    VERIFY(!power(1,255,50,0,false).charging);

    if(argc>1&&std::string_view(argv[1])=="--live"){
        Telemetry sampler;
        auto connected=readAccessories();
        std::cout<<"connected devices reporting power="<<connected.size()<<std::endl;
        for(const auto& d:connected)VERIFY(!d.name.empty()&&d.percent>=0&&d.percent<=100);
        sampler.accessories(true,1);
        sampler.accessories(false,2);
        VERIFY(sampler.view().accessories.empty());
        for(int i=0;i<4;++i){
            if(i)std::this_thread::sleep_for(1600ms);
            sampler.sample(true,true);
            const auto& v=sampler.view();
            auto load=v.load();
            std::cout<<"cpu="<<load.cpu<<" memory="<<load.memory<<" gpu="<<load.gpu
                     <<" battery="<<v.battery.percent<<" ac="<<(v.battery.source==Source::Outlet)
                     <<" absent="<<(v.battery.presence==Presence::Absent)<<'\n';
            VERIFY(v.totalBytes>0&&v.usedBytes<=v.totalBytes);
            VERIFY(load.memory>=0&&load.memory<=100);
            VERIFY((i==0?load.cpu==-1:load.cpu>=0)&&load.cpu<=100);
            VERIFY(load.gpu>=-1&&load.gpu<=100);
        }
        sampler.sample(false,true);
        VERIFY(sampler.view().load()==LoadSample{}&&sampler.view().totalBytes==0);
        sampler.sample(true,false);
        VERIFY(sampler.view().load().cpu==-1&&sampler.view().load().gpu==-1);
        VERIFY(sampler.view().battery==PowerSample{});
        sampler.sample(false,false);
        VERIFY(sampler.view()==TelemetryView{});
        sampler.stop();
        sampler.sample(true,false);
        sampler.stop();
        VERIFY(sampler.view()==TelemetryView{});
    }
    std::cout<<"telemetry OK\n";
    return 0;
}catch(const std::exception& e){
    std::cerr<<"telemetry failed: "<<e.what()<<'\n';
    return 1;
}

#include "Telemetry.h"
#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace widgets {
namespace telemetry_detail {
int busyPercent(Times before,Times now){
    if(now.kernel<before.kernel||now.user<before.user||now.idle<before.idle)return -1;
    // GetSystemTimes includes idle time in kernel time.
    const auto total=(now.kernel-before.kernel)+(now.user-before.user);
    const auto idle=now.idle-before.idle;
    if(total==0||idle>total)return -1;
    return int(std::lround(100.*double(total-idle)/double(total)));
}

int gpuPercent(std::span<const Engine> engines){
    // Sum the process slices of each physical engine. Independent parallel
    // engines can overlap in time, so use the busiest one, not their sum.
    std::unordered_map<std::wstring_view,double> totals;
    double peak=-1;
    for(const auto& [name,value]:engines){
        if(value<0||!std::isfinite(value))continue;
        const auto first=name.find(L"luid_");
        if(first==name.npos)continue;
        const auto engine=name.find(L"_eng_",first);
        if(engine==name.npos)continue;
        const auto end=name.find_first_not_of(L"0123456789",engine+5);
        if(end==engine+5)continue;
        const auto key=name.substr(first,end==name.npos?end:end-first);
        peak=std::max(peak,totals[key]+=value);
    }
    return int(std::lround(std::min(100.,peak)));
}

PowerSample power(unsigned line,unsigned flags,unsigned percent,unsigned seconds,bool saver){
    using Source=PowerSample::Source;
    using Presence=PowerSample::Presence;
    PowerSample v;
    if(line==AC_LINE_ONLINE)v.source=Source::Outlet;
    if(line==AC_LINE_OFFLINE)v.source=Source::Battery;
    // 255 means unknown. It also happens to include all of the flag bits.
    if(flags!=BATTERY_FLAG_UNKNOWN&&(flags&BATTERY_FLAG_NO_BATTERY)){
        v.presence=Presence::Absent;
        return v;
    }
    if(percent<=100)v.percent=int(percent);
    if(flags!=BATTERY_FLAG_UNKNOWN||v.percent>=0||v.source==Source::Battery)
        v.presence=Presence::Present;
    v.charging=flags!=BATTERY_FLAG_UNKNOWN&&(flags&BATTERY_FLAG_CHARGING)!=0;
    v.saver=saver;
    if(v.source==Source::Battery&&!v.charging&&seconds!=BATTERY_LIFE_UNKNOWN&&seconds>0)
        v.remainingMinutes=int((std::uint64_t(seconds)+59)/60);
    return v;
}
}

namespace {
using namespace telemetry_detail;
using namespace std::chrono_literals;
std::uint64_t ticks(FILETIME ft){
    return (std::uint64_t(ft.dwHighDateTime)<<32)|ft.dwLowDateTime;
}

class GpuQuery {
    PDH_HQUERY query{};
    PDH_HCOUNTER counter{};
    std::vector<PDH_FMT_COUNTERVALUE_ITEM_W> buffer;
public:
    GpuQuery()=default;
    GpuQuery(const GpuQuery&)=delete;
    ~GpuQuery(){close();}
    void close(){
        if(query)PdhCloseQuery(query);
        query=nullptr;counter=nullptr;
        decltype(buffer){}.swap(buffer);
    }
    bool open(){
        close();
        if(PdhOpenQueryW(nullptr,0,&query)!=ERROR_SUCCESS)return false;
        if(PdhAddEnglishCounterW(query,LR"(\GPU Engine(*)\Utilization Percentage)",0,&counter)
            !=ERROR_SUCCESS||PdhCollectQueryData(query)!=ERROR_SUCCESS){
            close();
            return false;
        }
        return true;
    }
    int read(){
        if(PdhCollectQueryData(query)!=ERROR_SUCCESS)return -1;
        DWORD count=0,bytes=0;
        // Instances can come and go between the sizing and data calls.
        for(int attempt=0;attempt<3;++attempt){
            bytes=DWORD(buffer.size()*sizeof(buffer.front()));
            auto status=PdhGetFormattedCounterArrayW(counter,PDH_FMT_DOUBLE,&bytes,&count,
                                                       buffer.empty()?nullptr:buffer.data());
            if(status==PDH_MORE_DATA){
                if(!bytes||bytes>16*1024*1024)return -1;
                buffer.resize((bytes+sizeof(buffer.front())-1)/sizeof(buffer.front()));
                continue;
            }
            if(status!=ERROR_SUCCESS||count>buffer.size())return -1;
            std::vector<Engine> engines;
            engines.reserve(count);
            for(DWORD i=0;i<count;++i){
                auto& item=buffer[i];
                auto& fmt=item.FmtValue;
                if(item.szName&&(fmt.CStatus==PDH_CSTATUS_VALID_DATA||fmt.CStatus==PDH_CSTATUS_NEW_DATA))
                    engines.push_back({item.szName,fmt.doubleValue});
            }
            return gpuPercent(engines);
        }
        return -1;
    }
};
}

struct Telemetry::Impl {
    Times lastCpu{};
    ULONGLONG lastTick{};
    bool cpuReady=false;
    std::mutex lock;
    std::condition_variable wake;
    bool active=false,request=false,closing=false;
    unsigned generation=0;
    int latest=-1;
    std::thread worker;

    ~Impl(){
        {
            std::lock_guard guard(lock);
            closing=true;
        }
        wake.notify_one();
        if(worker.joinable())worker.join();
    }

    void suspend(){
        cpuReady=false;
        lastTick=0;
        std::lock_guard guard(lock);
        if(!active)return;
        active=false;
        latest=-1;
        ++generation;
        request=true;
        wake.notify_one();
    }

    int gpu(){
        // PDH can wait on a driver. Neither opening nor sampling a query
        // holds the mutex or runs on the UI thread.
        std::lock_guard guard(lock);
        if(!worker.joinable()){
            try{worker=std::thread([this]{run();});}
            catch(...){return -1;}
        }
        active=true;
        request=true;
        wake.notify_one();
        return latest;
    }

    void run(){
        GpuQuery pdh;
        bool primed=false;
        ULONGLONG retry=0;
        unsigned epoch=0;
        std::unique_lock guard(lock);
        for(;;){
            wake.wait(guard,[this]{return closing||request;});
            if(closing)return;
            request=false;
            const bool enabled=active;
            const auto token=generation;
            guard.unlock();
            if(!enabled||epoch!=token){
                pdh.close();
                primed=false;retry=0;
                epoch=token;
            }
            int result=-1;
            if(enabled&&GetTickCount64()>=retry){
                try{
                    if(!primed){
                        primed=pdh.open();
                        if(primed){
                            // Rate counters need two readings. Prime once so
                            // the first regular tick can show a real value.
                            guard.lock();
                            wake.wait_for(guard,700ms,[&]{return closing||token!=generation;});
                            if(closing||token!=generation)continue;
                            guard.unlock();
                        }
                    }
                    if(primed)result=pdh.read();
                }catch(...){result=-1;}
                if(result<0){
                    pdh.close();
                    primed=false;
                    retry=GetTickCount64()+60000;
                }
            }
            guard.lock();
            if(token==generation)latest=result;
        }
    }
};

Telemetry::Telemetry()=default;
Telemetry::~Telemetry()=default;
void Telemetry::stop(){
    impl.reset();
    current={};
}

void Telemetry::sample(bool system,bool battery){
    using namespace telemetry_detail;
    current.battery={};
    if(battery){
        SYSTEM_POWER_STATUS p{};
        if(GetSystemPowerStatus(&p))
            current.battery=power(p.ACLineStatus,p.BatteryFlag,p.BatteryLifePercent,p.BatteryLifeTime,
                                  p.SystemStatusFlag==1);
    }
    if(!system){
        if(impl&&impl->lastTick){
            impl->suspend();
            current.history={};
            current.totalBytes=current.usedBytes=0;
        }
        return;
    }
    if(!impl)impl=std::make_unique<Impl>();
    auto& sampler=*impl;
    const auto now=GetTickCount64();
    if(sampler.lastTick&&now-sampler.lastTick<900)return;
    sampler.lastTick=now;
    LoadSample load;
    FILETIME idle{},kernel{},user{};
    if(GetSystemTimes(&idle,&kernel,&user)){
        Times next{ticks(idle),ticks(kernel),ticks(user)};
        if(sampler.cpuReady)load.cpu=busyPercent(sampler.lastCpu,next);
        sampler.lastCpu=next;
        sampler.cpuReady=true;
    }else sampler.cpuReady=false;
    MEMORYSTATUSEX m{};
    m.dwLength=sizeof(m);
    current.totalBytes=current.usedBytes=0;
    if(GlobalMemoryStatusEx(&m)&&m.ullTotalPhys&&m.ullAvailPhys<=m.ullTotalPhys){
        current.totalBytes=m.ullTotalPhys;
        current.usedBytes=m.ullTotalPhys-m.ullAvailPhys;
        load.memory=int(std::lround(100.*double(current.usedBytes)/double(current.totalBytes)));
    }
    load.gpu=sampler.gpu();
    auto& history=current.history;
    std::move(history.begin()+1,history.end(),history.begin());
    history.back()=load;
}
} // namespace widgets

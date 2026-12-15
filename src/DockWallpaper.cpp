#include "Dock.h"
#include "GlassVisibility.h"

namespace dock {
void App::wallpaperModeChanged(){
    ++generation;
    nextVisibility=0;
    cadence={};
    KillTimer(window,sampleLayer);
    if(config.wallpaperMode!=2 && sources.hasLayer())
        SetTimer(window,sampleLayer,40,nullptr);
}

void App::requestFrame(){
    KillTimer(window,sampleLayer);
    if(config.wallpaperMode==2 || !sources.hasLayer())return;
    if(opaque||blocked()||!gpu){
        SetTimer(window,sampleLayer,1300,nullptr);
        return;
    }
    WallpaperFeed::Request job{};
    job.generation=generation;
    std::array<HWND,1+widgets::cardCount> targets{};
    // The isolated source must be the sole wallpaper child, positioned
    // exactly on one monitor. The Dock and cards can live on different ones.
    auto include=[&](size_t i,HMONITOR screen,HWND target){
        if(!target||!screen||!IsWindowVisible(target)||IsIconic(target))return;
        auto art=sources.layer(screen);
        if(!art || (job.monitor && job.monitor!=screen))return;
        job.monitor=screen;
        job.source=art;
        targets[i]=target;
    };
    if(!config.hidden&&!layer&&!edge.fullyCovered())include(0,monitor,window);
    if(desk.awake&&!desk.raised&&!desk.locked){
        for(const auto& card:desk.cards)if(desk.state.slots[card.id].visible)
            include(1+card.id,card.monitor,card.hwnd);
    }
    const auto now=GetTickCount64();
    if(now>=nextVisibility || targets!=previousTargets){
        previousTargets=targets;
        visibleMask=job.monitor?visibleGlass(targets):0;
        nextVisibility=now+750;
    }
    if(!visibleMask){
        ++pauses;
        SetTimer(window,sampleLayer,800,nullptr);
        return;
    }
    for(size_t i=0;i<targets.size();++i){
        auto& area=job.areas[i];
        if(!(visibleMask&(1u<<i))||!GetWindowRect(targets[i],&area))continue;
        // Include the glass shadow, off-axis rays and coarse mip footprints.
        const auto margin=std::min(area.right-area.left,area.bottom-area.top)*2/3;
        InflateRect(&area,margin,margin);
    }
    if(!feed.request(window,job))SetTimer(window,sampleLayer,500,nullptr);
    else SetTimer(window,sampleLayer,3000,nullptr); // Recovery if a notification is dropped.
}

void App::acceptFrame(){
    WallpaperFeed::Result result;
    if(!feed.take(result))return;
    struct Release {
        WallpaperFeed& reader;
        ~Release(){reader.release();}
    } release{feed};
    const auto& job=result.request;
    if(job.generation!=generation)return;
    KillTimer(window,sampleLayer);
    if(config.wallpaperMode==2)return;
    if(opaque||blocked()||!gpu||sources.layer(job.monitor)!=job.source){
        ++generation;
        SetTimer(window,sampleLayer,800,nullptr);
        return;
    }
    auto* target=&background;
    if(job.monitor!=monitor){
        const auto other=desk.backgrounds.find(job.monitor);
        if(other==desk.backgrounds.end()||!other->second){
            ++generation;
            SetTimer(window,sampleLayer,800,nullptr);
            return;
        }
        target=other->second.get();
    }
    auto redraw=[&](unsigned mask){
        if((mask&1u)&&job.monitor==monitor&&IsWindowVisible(window))dirty=true;
        for(auto& card:desk.cards)
            if((mask&(2u<<card.id))&&card.monitor==job.monitor)card.dirty=true;
    };
    const auto& delta=result.delta;
    if(!result.frame || !IsWindow(job.source) ||
       !target->applyWallpaperFrame(gpu->device(),*result.frame,delta.regions)){
        // During relaunch the worker can briefly disappear or print a black
        // frame. Fall back once and keep checking, never display the old scene.
        ++generation;
        if(!misses || target->view()){
            target->stop();
            redraw(~0u);
        }
        ++misses;
        SetTimer(window,sampleLayer,2000,nullptr);
        return;
    }
    ++samples;
    readTime+=result.elapsed;
    if(job.monitor==monitor){
        wallpaperDirty=false;
        wallpaperHost=job.source;
    }
    if(target->lastUpload()){
        ++uploads;
        for(auto r:delta.regions)
            uploadPixels+=ULONGLONG(r.right-r.left)*(r.bottom-r.top);
        redraw(delta.redraw?delta.redraw:~0u);
    }
    if(desk.test){
        SetPropW(window,L"MotionSamples",HANDLE(UINT_PTR(samples)));
        SetPropW(window,L"MotionUploads",HANDLE(UINT_PTR(uploads)));
    }
    const UINT period=cadence.interval(config.wallpaperMode,delta.redraw!=0,delta.animated,result.elapsed);
    SetTimer(window,sampleLayer,period>result.elapsed?period-result.elapsed:USER_TIMER_MINIMUM,nullptr);
}
} // namespace dock

#include "App.h"
#include "../GlassVisibility.h"

namespace widgets {
void App::ambient(bool checkExposure){
    if(!awake)return;
    const auto now=GetTickCount64();
    unsigned loadMask=0,powerMask=0,skyMask=0,heldMask=0,peekMask=0;
    std::array<HWND,maxCards> windows{};
    for(auto& card:cards){
        const auto bit=1u<<card.index;
        const bool live=!locked&&!state.desktopHidden && card.monitor!=fullscreen && state.slot(card.index).visible;
        const bool isWeather=card.view.kind==Kind::Weather;
        const auto layer=live&&isWeather&&!reduced&&!contrast&&!opaque&&!raised?
            forecastLayer(card.view.weather):WeatherLayer{};
        if(card.climate!=layer){
            card.climate=layer;
            card.nextWeatherFrame=0;
            card.condensation.reset();
            card.dirty=true;
        }
        if(!live)continue;
        if(card.view.kind==Kind::System)loadMask|=bit;
        else if(card.view.kind==Kind::Battery){
            powerMask|=bit;
            if(card.keepLoadUntil>now&&state.stackOf(card.index)>=0)peekMask|=bit;
        }
        else if(layer.sky!=Sky::None&&card.hasSurface)skyMask|=bit;
        else continue;
        windows[card.index]=card.hwnd;
        if(card.held)heldMask|=bit;
    }
    const unsigned requested=loadMask|powerMask|skyMask;
    if(!requested){
        KillTimer(root(),ambientTimer);
        if(samplingLoad||samplingPower)telemetry.sample(false,false);
        telemetry.accessories(false,now);
        samplingLoad=samplingPower=false;
        nextSample=nextExposure=exposedMask=0;
        return;
    }
    // Reuse the same conservative occlusion check as live wallpaper. Never
    // enumerate desktop windows for every drop or run a timer per instance.
    if(checkExposure||now>=nextExposure){
        exposedMask=test||raised?requested:dock::visibleGlass({windows.data(),cards.size()});
        nextExposure=now+900;
    }
    const unsigned visible=exposedMask|heldMask;
    const bool system=(visible&(loadMask|peekMask))!=0,power=(visible&powerMask)!=0;
    if(system!=samplingLoad||power!=samplingPower||((system||power)&&now>=nextSample)){
        telemetry.sample(system,power);
        samplingLoad=system;samplingPower=power;
        nextSample=now+(system?2000:30000);
    }
    telemetry.accessories(power&&state.accessoryPower,now);
    const auto& data=telemetry.view();
    auto due=system||power?std::min(nextSample,nextExposure):nextExposure;
    for(auto& card:cards){
        const unsigned bit=(1u<<card.index)&visible;
        if(!bit)continue;
        if(bit&skyMask){
            if(now>=card.nextWeatherFrame){
                card.dirty=true;
                card.nextWeatherFrame=now+card.climate.period(card.condensation.count!=0);
            }
            due=std::min(due,card.nextWeatherFrame);
        }
        if((bit&loadMask)&&card.view.telemetry!=data){
            card.view.telemetry=data;card.dirty=true;
        }
        if((bit&powerMask)&&(card.view.telemetry.battery!=data.battery||
                              card.view.telemetry.accessories!=data.accessories)){
            card.view.telemetry.battery=data.battery;
            card.view.telemetry.accessories=data.accessories;
            card.dirty=true;
        }
    }
    SetTimer(root(),ambientTimer,UINT(due>now?due-now:20),nullptr);
}
} // namespace widgets

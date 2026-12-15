#pragma once
#include "Widgets.h"
#include "../Renderer.h"
#include <algorithm>
#include <cmath>

namespace widgets {
enum class Sky { None, Sun, Cloud, Rain, Snow, Storm, Fog };

struct WeatherLayer {
    Sky sky=Sky::None;
    float strength=0;
    bool day=true;
    bool operator==(const WeatherLayer&)const=default;

    float rain() const {return sky==Sky::Rain||sky==Sky::Storm?strength:0.f;}
    unsigned period(bool wipe)const{
        // The existing frame limiter handles pointer movement separately.
        switch(sky){
        case Sky::Sun:return day?120:160;
        case Sky::Cloud:return 120;
        case Sky::Snow:case Sky::Rain:case Sky::Storm:return 50;
        case Sky::Fog:return wipe?50:125;
        default:return 0;
        }
    }
};
inline WeatherLayer forecastLayer(const WeatherView& v){
    if(!v.valid)return {};
    switch(v.code){
    case 0:return {Sky::Sun,1,v.day};
    case 1:return {Sky::Sun,.69f,v.day};
    case 2:return {Sky::Cloud,.64f,v.day};
    case 3:return {Sky::Cloud,1,v.day};
    case 45:case 48:return {Sky::Fog,v.code==45?.86f:1.f,v.day};
    case 51:case 53:case 56:return {Sky::Rain,.24f,v.day};
    case 55:case 57:case 61:case 66:case 80:return {Sky::Rain,.46f,v.day};
    case 63:case 67:case 81:return {Sky::Rain,.72f,v.day};
    case 65:case 82:return {Sky::Rain,1,v.day};
    case 71:case 77:return {Sky::Snow,.48f,v.day};
    case 73:case 85:return {Sky::Snow,.74f,v.day};
    case 75:case 86:return {Sky::Snow,1,v.day};
    case 95:case 96:case 97:case 99:return {Sky::Storm,1,v.day};
    default:return {};
    }
}

struct Condensation {
    // Sample in card-local units. Sparse events remain connected even on
    // fast swipes. A leave always ends the stroke, never teleport the brush.
    struct Stroke {
        float x0,y0,x1,y1;
        ULONGLONG born;
    };
    std::array<Stroke,12> path{};
    int count=0;
    bool connected=false;
    void end(){connected=false;}
    void reset(){count=0;end();}
    void trace(float x,float y,ULONGLONG now){
        float x0=x,y0=y;
        if(connected&&count){
            auto& last=path[count-1];
            if(now-last.born<220){
                x0=last.x1;y0=last.y1;
                const float dx=x-x0,dy=y-y0;
                if(dx*dx+dy*dy<1.f)return;
                // Fit a short straight span, preserving turns. The length
                // limit also keeps individual evaporation times local.
                float vx=x-last.x0,vy=y-last.y0;
                const float turn=dx*vy-dy*vx,dist=vx*vx+vy*vy;
                if(dist<=26.f*26.f&&turn*turn<=1.5f*dist&&dx*vx+dy*vy>0){
                    last.x1=x;last.y1=y;last.born=now;
                    return;
                }
            }
        }
        if(count==int(path.size())){
            std::move(path.begin()+1,path.end(),path.begin());
            --count;
        }
        path[count++]={x0,y0,x,y,now};
        connected=true;
    }
    void submit(luma::Frame& frame,ULONGLONG now){
        constexpr ULONGLONG lifetime=4000;
        int live=0;
        for(int i=0;i<count;++i){
            const auto s=path[i];
            auto age=now-s.born;
            if(age>=lifetime)continue;
            const float t=std::clamp((float(age)-500.f)/3500.f,0.f,1.f);
            frame.wipes[live]={s.x0,s.y0,s.x1,s.y1};
            frame.wipeWeights[live]=1.f-t*t*(3.f-2.f*t);
            path[live++]=s;
        }
        count=live;
        frame.weatherPad=float(count);
        if(!count)end();
    }
};
} // namespace widgets

#pragma once
#include <cmath>
#include <algorithm>
namespace luma {
struct Spring {
    float x=0,v=0;
    bool step(float goal,float dt,float frequency,bool instant=false){
        // Exact underdamped solution: retarget in flight without dropping velocity.
        const float a=frequency*.89f,b=frequency*.45596f;
        float displacement=x-goal;
        float decay=std::exp(-a*dt),c=std::cos(b*dt),s=std::sin(b*dt)/b;
        x=goal+decay*(displacement*c+(v+a*displacement)*s);
        v=decay*(v*c-(frequency*frequency*displacement+a*v)*s);
        if(instant || (std::abs(x-goal)<.0003f && std::abs(v)<.012f)){
            x=goal;v=0;return false;
        }
        return true;
    }
};
struct Motion {
    Spring force,light,lift;
    bool tick(float dt,float response,bool pressed,bool hover,bool raised,bool reduce) {
        float f=std::clamp(response,.4f,2.f);
        bool active=force.step(pressed?1.f:0.f,dt,(pressed?55.f:35.f)*f,reduce);
        active|=light.step(hover?1.f:0.f,dt,34*f,reduce);
        active|=lift.step(raised?1.f:0.f,dt,33*f,reduce);
        return active;
    }
};
}

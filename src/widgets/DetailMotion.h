#pragma once
#include <algorithm>

namespace widgets {
// The linear clock is shared by each part of an expanding card. Reversing
// direction changes only its sign. No queued callbacks or idle repaint timer.
struct DetailMotion {
    bool open=false,still=false;
    float phase=0.f;
    float value() const {return phase*phase*(3.f-2.f*phase);}
    bool tick(float seconds,bool reduced){
        still=reduced;
        const float end=open?1.f:0.f;
        if(reduced)phase=end;
        else if(phase!=end){
            phase=std::clamp(phase+(open?1.f:-1.f)*seconds/.32f,0.f,1.f);
        }
        return phase!=end;
    }
};
}

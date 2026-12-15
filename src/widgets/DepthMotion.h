#pragma once
#include "../Presentation.h"

namespace widgets {
// The foreground moves under pressure only. Hover leaves the surface at rest.
struct DepthMotion {
    luma::Spring offsetX,offsetY;
    float shiftX=0,shiftY=0;
    void reset(){*this={};}
    bool update(const luma::Frame& f,float dt,bool reduced,bool fixedContent){
        if(reduced){
            reset();
            return false;
        }
        const float x=std::clamp(2.f*(f.tx-f.cx)/f.w,-1.f,1.f);
        const float y=std::clamp(2.f*(f.ty-f.cy)/f.h,-1.f,1.f);
        const float zoom=f.h/168.f;
        bool moving=false;
        // The content drifts away from the compressed edge. Whole glyphs
        // are translated as a layer; inline editors and badges stay fixed.
        moving|=offsetX.step(fixedContent?0.f:-x*3.15f*f.pressure,dt,38.f,fixedContent);
        moving|=offsetY.step(fixedContent?0.f:(.8f-2.5f*y)*f.pressure,dt,38.f,fixedContent);
        shiftX=fixedContent?0.f:offsetX.x*zoom;
        shiftY=fixedContent?0.f:offsetY.x*zoom;
        return moving;
    }
};
} // namespace widgets

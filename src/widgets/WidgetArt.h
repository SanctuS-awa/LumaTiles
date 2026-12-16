#pragma once
#include "Widgets.h"
#include <algorithm>
#include <cmath>

namespace luma { class Renderer; }

namespace widgets {
// Retarget from the last presented positions, including partially revealed
// pages. No render target or animation timer is allocated per hidden page.
struct PageTurn {
    struct Layer {
        int id;
        View view;
        float start,end;
        float position(float progress)const{return start+(end-start)*progress;}
    };
    float arrival=0,progress=0;
    std::vector<Layer> leaving;
    float position()const{return arrival*(1-progress);}
    void target(int oldId,const View& oldView,int nextId,int direction){
        const float was=position();
        float enter=float(direction);
        for(auto& page:leaving){
            page.start=page.position(progress);
            if(page.id==nextId)enter=page.start;
        }
        std::erase_if(leaving,[&](const Layer& page){
            return page.id==nextId||std::abs(page.start)>=.998f;
        });
        if(std::abs(was)<.998f)
            leaving.push_back({oldId,oldView,was,enter>0?-1.f:1.f});
        arrival=enter;progress=0;
    }
};
struct StackVisual {
    int page=0,count=0,direction=1; // Zero-based, next page enters from below.
    float hover=0,progress=1; // Spring position may travel slightly past 1.
    float editScale=0,editPad=0;
    const PageTurn* previous=nullptr; // Borrowed for this paint only.
};
// Render after the glass pass into the same back buffer. scale includes the
// current press transform, and (cx,cy) is the centre in physical pixels.
void paint(luma::Renderer&,const State&,const View&,float scale,float cx,float cy,
           const StackVisual& stack={});
// Host checks the outer silhouette before passing unscaled local DIP coordinates.
int hit(const State&,const View&,float x,float y);
}

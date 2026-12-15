#pragma once
#include "Widgets.h"

namespace luma { class Renderer; }

namespace widgets {
struct StackVisual {
    int page=0,count=0,direction=1; // Zero-based, next page enters from below.
    float hover=0,progress=1;
    const View* previous=nullptr; // Borrowed for this paint only.
};
// Render after the glass pass into the same back buffer. scale includes the
// current press transform, and (cx,cy) is the centre in physical pixels.
void paint(luma::Renderer&,const State&,const View&,float scale,float cx,float cy,
           const StackVisual& stack={});
// Host checks the outer silhouette before passing unscaled local DIP coordinates.
int hit(const State&,const View&,float x,float y);
}

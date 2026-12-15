#pragma once
#include "Widgets.h"

namespace luma { class Renderer; }

namespace widgets {
// Render after the glass pass into the same back buffer. scale includes the
// current press transform, and (cx,cy) is the centre in physical pixels.
void paint(luma::Renderer&,const State&,const View&,float scale,float cx,float cy);
// Host checks the outer silhouette before passing unscaled local DIP coordinates.
int hit(const State&,const View&,float x,float y);
}

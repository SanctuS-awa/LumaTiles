#pragma once
#include "Widgets.h"
#include <cmath>
#include <algorithm>
namespace widgets {
inline constexpr int margin=26;
inline int px(float v){return int(std::lround(v));}
struct Layout {
    RECT work{};
    float scale=1;
    int w=0,h=0,pad=0;
    int width() const {return w+2*pad;}
    int height() const {return h+2*pad;}
    int xRange() const {return std::max(0,int(work.right-work.left)-w);}
    int yRange() const {return std::max(0,int(work.bottom-work.top)-h);}
    RECT rect(POINT top) const {return {top.x,top.y,top.x+w,top.y+h};}
    POINT limit(POINT pos) const {
        return {std::clamp(pos.x,work.left,work.left+xRange()),std::clamp(pos.y,work.top,work.top+yRange())};
    }
    POINT position(int index,const Slot& slot) const {
        if(slot.placed) return limit({work.left+px(float(slot.x*xRange())),work.top+px(float(slot.y*yRange()))});
        int offset=px((side+gap)*scale);
        int inset=px(24*scale);
        const int row=index<2?0:index-1;
        return limit({work.right-inset-px(wide*scale)+(index==1?offset:0),work.top+inset+row*offset});
    }
    void remember(POINT top,Slot& s,const wchar_t* display) const {
        auto p=limit(top);
        s.placed=true;s.monitor=display;
        s.x=double(p.x-work.left)/std::max(1,xRange());
        s.y=double(p.y-work.top)/std::max(1,yRange());
    }
    // Snap to working-area insets, align sibling edges or leave one grid gap.
    POINT snap(POINT p,const std::array<RECT,cardCount>& others) const {
        int threshold=px(8*scale), pitch=px(gap*scale), inset=px(24*scale);
        auto best=[](LONG origin,LONG& current,LONG candidate,int thresholdPx){
            if(std::abs(origin-candidate)<thresholdPx) {current=candidate;return int(std::abs(origin-candidate));}
            return thresholdPx;
        };
        int tx=threshold,ty=threshold;
        POINT q=p;
        auto ax=[&](LONG x){tx=best(p.x,q.x,x,tx);};
        auto ay=[&](LONG y){ty=best(p.y,q.y,y,ty);};
        ax(work.left+inset);ax(work.right-w-inset);
        ay(work.top+inset);ay(work.bottom-h-inset);
        for(const RECT& r:others)if(!IsRectEmpty(&r)){
            ax(r.left);ax(r.right-w);ay(r.top);ay(r.bottom-h);
            if(p.y<=r.bottom+pitch && p.y+h>=r.top-pitch){ax(r.right+pitch);ax(r.left-w-pitch);}
            if(p.x<=r.right+pitch && p.x+w>=r.left-pitch){ay(r.bottom+pitch);ay(r.top-h-pitch);}
        }
        return limit(q);
    }
};
inline Layout measure(RECT w,unsigned dpi,int zoom,int index){
    zoom=std::clamp(zoom,minZoom,maxZoom);
    float s=std::min({dpi/96.f*zoom*.01f,(w.right-w.left)/(wide+48.f),(w.bottom-w.top)/(3*side+2*gap+48.f)});
    s=std::max(.2f,s);
    return {w,s,px(s*(index>=2?wide:side)),px(s*side),px(s*margin)};
}
} // namespace widgets

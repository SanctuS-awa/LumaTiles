#pragma once
#include "Presentation.h"
#include <algorithm>
#include <vector>

namespace dock {
// All dimensions below are in DIPs until Layout converts them to client pixels.
constexpr int MaxPins=24;
constexpr float scales[]={.82f,1.f,1.2f};
constexpr int border=24;
constexpr int gap=12;
constexpr int settingsWidth=52;

inline int iconPercent(int size,int iconScale) {
    if(iconScale) return std::clamp(iconScale,70,140);
    return int(std::lround(100.f*scales[std::clamp(size,0,2)]));
}

struct Layout {
    luma::Shape glass{};
    int count{},width{},height{};
    float dpi=1,scale=1;
    RECT range{}; // Legal positions of the HWND's top left, including both ends.
    int px(float dip) const { return int(std::lround(dip*dpi)); }
    float midX() const { return width*.5f; }
    float midY() const { return height*.5f; }
    float pitch() const { return 56*scale; }
    // Keep the add button or the pins centred in the area left of Settings.
    // The last toolbar child is always Settings, never a reorder destination.
    int gearIndex() const { return std::max(1,count); }
    float gearX() const { return midX()+(glass.width*.5f-31)*scale; }
    float slot(int i) const { return midX()-settingsWidth*.5f*scale+(i-(gearIndex()-1)*.5f)*pitch(); }
    float buttonX(int i) const { return i==gearIndex()?gearX():slot(i); }
    void measure(RECT work,UINT density,int n,int size,int iconScale=0) {
        count=n;
        dpi=density/96.f;
        glass={(n?56.f*n+16.f:144.f)+settingsWidth,68,20};
        const int margin=px(gap),pad=px(border);
        float fit=std::min((work.right-work.left-2*margin)/glass.width,
                           (work.bottom-work.top-2*margin)/glass.height);
        const float requested=dpi*(iconPercent(size,iconScale)/100.f);
        scale=std::max(.1f,std::min(requested,fit));
        width=int(std::lround(glass.width*scale))+2*pad;
        height=int(std::lround(glass.height*scale))+2*pad;
        range={work.left+margin-pad,work.top+margin-pad,work.right-margin+pad-width,work.bottom-margin+pad-height};
        range.right=std::max(range.left,range.right);
        range.bottom=std::max(range.top,range.bottom);
    }
    POINT position(double x,double y) const {
        return {range.left+std::lround(x*(range.right-range.left)),range.top+std::lround(y*(range.bottom-range.top))};
    }
    bool inside(POINT p,const luma::Pose& pose) const {
        float z=scale*(1+.018f*std::clamp(pose.motion.force.x,0.f,1.f));
        float x=std::max(0.f,std::abs(p.x-pose.x)/z-glass.width*.5f+glass.radius);
        float y=std::max(0.f,std::abs(p.y-pose.y)/z-glass.height*.5f+glass.radius);
        return x*x+y*y<=glass.radius*glass.radius;
    }
    int nearest(float x) const {
        if(!count) return -1;
        return std::clamp(int(std::round((x-slot(0))/pitch())),0,count-1);
    }
    int insertion(float x) const {
        if(!count) return 0;
        return std::clamp(int(std::ceil((x-slot(0))/pitch())),0,count);
    }
    bool overGear(POINT p,const luma::Pose& pose) const {
        return std::abs(p.x-gearX())<=21*scale && std::abs(p.y-pose.y)<=22*scale;
    }
    int target(POINT p,const luma::Pose& pose) const {
        if(!inside(p,pose))return -1;
        if(overGear(p,pose))return gearIndex();
        if(!count)return std::abs(p.x-slot(0))<=56*scale && std::abs(p.y-pose.y)<=20*scale ? 0 : -1;
        const int i=nearest(float(p.x));
        return std::abs(p.x-slot(i))<=26*scale && std::abs(p.y-pose.y)<=26*scale ? i : -1;
    }
};

// A second, wider threshold prevents repeated attach/detach on the boundary.
struct Snap {
    int anchor=-1;
    LONG adjust(LONG x,LONG lo,LONG hi,float dpi,bool centre) {
        const LONG stops[]={lo,hi,lo+(hi-lo)/2};
        if(anchor>=0 && std::abs(x-stops[anchor])<22*dpi)return stops[anchor];
        anchor=-1;
        for(int i=0;i<(centre?3:2);++i)
            if(std::abs(x-stops[i])<=(i==2?8:12)*dpi){ anchor=i;return stops[i]; }
        return std::clamp(x,lo,hi);
    }
    static double fraction(LONG x,LONG lo,LONG hi,double fallback) {
        return lo==hi ? fallback : std::clamp(double(x-lo)/(hi-lo),0.,1.);
    }
};

inline int previewSlot(int i,int from,int to) {
    if(i==from)return to;
    if(from<i && i<=to)return i-1;
    if(to<=i && i<from)return i+1;
    return i;
}
template<typename T> void reorder(std::vector<T>& v,int from,int to) {
    if(from<to)std::rotate(v.begin()+from,v.begin()+from+1,v.begin()+to+1);
    if(from>to)std::rotate(v.begin()+to,v.begin()+from,v.begin()+from+1);
}
}

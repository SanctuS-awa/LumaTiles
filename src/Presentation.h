#pragma once
#include "Settings.h"
#include "Renderer.h"
#include "Motion.h"
namespace luma {
// Pixel geometry for a single frame. Contact is relative to the glass centre,
// so holding or re-grabbing it survives a change in stage coordinates.
struct Pose {
    float x=0,y=0,dx=0,dy=0,scale=1;
    Motion motion;
    bool contact=true;
    float zoomAt(float pressure) const { return scale*(1.f+.018f*pressure); }
    Frame snapshot(const Settings& s,unsigned w,unsigned h,RECT source,bool desktop,bool unavailable) const {
        return snapshot(s,w,h,source,desktop,unavailable,shapes[s.shape]);
    }
    Frame snapshot(const Settings& s,unsigned w,unsigned h,RECT source,bool desktop,bool unavailable, Shape shape) const {
        auto m=s.mat;
        float pressure=std::clamp(motion.force.x*s.pressure,0.f,1.f);
        float zoom=zoomAt(pressure);
        // The key light belongs to the room. The pointer only deforms the surface.
        const float angle=m.lightAngle*.01745329252f;
        float tw=float(std::max(1L,source.right-source.left)),th=float(std::max(1L,source.bottom-source.top));
        float spread=s.dispersion ? std::max(0.f,std::min({m.dispersion,m.ior-1,2-m.ior})):0.f;
        return {float(w),float(h),x,y,shape.width*zoom,shape.height*zoom,shape.radius*zoom,pressure,
            x+dx,y+dy,motion.light.x,float(s.refraction),m.ior,m.thickness,std::min(m.sag,m.thickness),m.roughness,
            std::cos(angle),std::sin(angle),m.reflection,spread,
            -source.left/tw,-source.top/th,1.f/tw,1.f/th,tw,th,float(m.adaptive),float(s.view),
            float(!desktop),float(unavailable),motion.lift.x,float(contact)};
    }
};
}

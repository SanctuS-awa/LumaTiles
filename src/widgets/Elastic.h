#pragma once
#include "../Renderer.h"
#include "../Motion.h"

namespace widgets {
struct Card;
struct Joint {
    float x=0,y=0,centre=0,half=0,reach=0,amount=0;
    float span=0,axisLength=0;
    bool attached=false;
    bool operator==(const Joint&)const=default;
};
struct JointPair {
    Joint own,peer;
    float score=0;
};
// Find the shared straight portion of the two facing edges in desktop pixels.
// Both meshes must aim at the same point, even for wide / compact neighbours.
inline JointPair planJoin(RECT a,RECT b,const Joint* previous=nullptr){
    const float ha=float(a.bottom-a.top),hb=float(b.bottom-b.top);
    const float span=std::min(ha,hb);
    if(span<=0 || a.left>=a.right || b.left>=b.right)return {};
    const float dx=float(std::max(b.left-a.right,a.left-b.right));
    const float dy=float(std::max(b.top-a.bottom,a.top-b.bottom));
    const bool horizontal=dx>dy;
    const float separation=std::max(dx,dy)/span;
    if(separation<=-.04f || separation>=.24f)return {};
    const float lo=float(horizontal?std::max(a.top,b.top):std::max(a.left,b.left));
    const float hi=float(horizontal?std::min(a.bottom,b.bottom):std::min(a.right,b.right));
    if(hi-lo<=.38f*span)return {};
    const float mid=.5f*(lo+hi);
    const float nx=horizontal?(b.left>a.left?1.f:-1.f):0.f;
    const float ny=horizontal?0.f:(b.top>a.top?1.f:-1.f);
    auto smooth=[](float t){t=std::clamp(t,0.f,1.f);return t*t*(3-2*t);};
    // Hysteresis belongs to the actual pair and its facing edges. Sliding
    // around a corner must not transplant a stretched neck onto a new edge.
    const bool continuing=previous&&previous->attached&&previous->x==nx&&previous->y==ny;
    if(!continuing&&separation>=.20f)return {};
    const float overlap=(hi-lo)/span;
    const bool attached=(continuing||(separation<=.115f&&overlap>=.56f))
                      &&overlap>=.46f&&separation>=-.02f;
    const float amount=attached?1.f:smooth((.20f-separation)/.085f)*smooth((separation+.04f)/.04f)
                                  *smooth((overlap-.38f)/.18f);
    // Cap the extension at 23.2 DIP per window (26 DIP available). Draw the
    // bridge out of its shoulders as the gap stretches from 14 to 40 DIP.
    const float strain=smooth((separation-.083f)/.157f);
    const float half=std::min(std::lerp(.345f,.125f,strain)*span,.5f*(hi-lo)-.085f*span);
    const float reach=.5f*std::max(0.f,separation)*span;
    auto joint=[&](RECT r,float h,float sign){
        float centre=horizontal?.5f*(r.top+r.bottom):.5f*(r.left+r.right);
        return Joint{nx*sign,ny*sign,(mid-centre)/h,half/h,reach/h+.018f,amount,
                     h,horizontal?float(r.right-r.left):h,attached};
    };
    return {joint(a,ha,1),joint(b,hb,-1),
            amount*(1.2f-std::abs(separation)+(continuing?.32f:0.f))};
}

struct Elastic {
    luma::Spring x,y,join;
    float driveX=0,driveY=0,hold=0;
    POINT previous{};
    ULONGLONG sampleTime=0;
    HMONITOR display{};
    HWND partner{};
    Joint neck{};
    void reset(){*this={};}
    void impulse(POINT screen,POINT grab,float scale,ULONGLONG now){
        const POINT from=sampleTime?previous:grab;
        if(screen.x==from.x && screen.y==from.y)return;
        // Coalesce sub-frame mouse samples before converting to DIP/s.
        if(sampleTime&&now-sampleTime<4)return;
        const float ms=sampleTime?std::clamp(float(now-sampleTime),4.f,80.f):16.f;
        previous=screen;sampleTime=now;
        const float speed=1000.f/(ms*std::max(.2f,scale));
        const float vx=(screen.x-from.x)*speed,vy=(screen.y-from.y)*speed;
        const float gain=.084f/std::sqrt(740.f*740.f+vx*vx+vy*vy);
        const float mix=(hold<=0||driveX*vx+driveY*vy<0)?1.f:std::min(1.f,ms/12.f);
        driveX=std::lerp(driveX,vx*gain,mix);
        driveY=std::lerp(driveY,vy*gain,mix);
        hold=.026f;
    }
    void link(Joint target,HWND peer){
        if(peer && ((partner&&partner!=peer) || neck.x!=target.x || neck.y!=target.y ||
                   std::abs(neck.centre-target.centre)>.28f))join={};
        if(peer)neck=target;
        else {
            // Retain the local shape during recoil, but drop the bond now.
            neck.amount=0;
            neck.attached=false;
        }
        partner=peer;
    }
    void release(){
        link({},nullptr);
        // A short fling may finish before the first vsync. Integrate its
        // impulse once instead of discarding it on button-up.
        if(hold>0&&x.x==0&&y.x==0)hold=.012f;
        else hold=driveX=driveY=0;
        sampleTime=0;
        display=nullptr;
    }
    // Same analytic oscillator as the press spring, with less damping for
    // glass inertia. The forced and free stages share position and velocity.
    static bool advance(luma::Spring& s,float goal,float dt,float frequency,float damping){
        if(s.x==goal&&s.v==0)return false;
        const float a=frequency*damping,b=frequency*std::sqrt(1.f-damping*damping);
        const float u=s.x-goal,decay=std::exp(-a*dt);
        const float c=std::cos(b*dt),k=std::sin(b*dt)/b;
        s.x=goal+decay*(u*c+(s.v+a*u)*k);
        s.v=decay*(s.v*c-(frequency*frequency*u+a*s.v)*k);
        if(std::abs(s.x-goal)<.0003f&&std::abs(s.v)<.012f){s={goal,0};return false;}
        return true;
    }
    bool tick(luma::Frame& f,float dt,bool reduced){
        if(reduced)reset();
        const float forced=std::min(hold,dt);
        if(forced>0){
            advance(x,driveX,forced,48.f,.72f);
            advance(y,driveY,forced,48.f,.72f);
            hold-=forced;
            if(hold==0)driveX=driveY=0;
        }
        bool moving=forced>0;
        if(dt>forced){
            moving|=advance(x,0,dt-forced,38.f,.435f);
            moving|=advance(y,0,dt-forced,38.f,.435f);
        }
        moving|=advance(join,neck.amount,dt,52.f,partner ? .86f : .52f);
        const float magnitude=x.x*x.x+y.x*y.x;
        constexpr float maxLag=.085f;
        const float limit=magnitude>maxLag*maxLag ? maxLag/std::sqrt(magnitude) : 1.f;
        f.dragX=x.x*limit;f.dragY=y.x*limit;
        f.joinX=neck.x;f.joinY=neck.y;
        // Pressure zoom can move the edge of a wide card by over three DIP.
        // Anchor both lips in physical screen coordinates throughout the press.
        const float span=std::min(f.w,f.h);
        const float ratio=span>0?neck.span/span:1.f;
        f.joinCentre=neck.centre*ratio;
        f.joinHalf=neck.half*ratio;
        float reach=neck.reach;
        if(span>0&&neck.span>0){
            const float axis=neck.x!=0?f.w:f.h,host=neck.x!=0?f.width:f.height;
            const float available=std::max(0.f,.5f*(host-axis)-1.f);
            reach=std::clamp(neck.reach*neck.span-.5f*(axis-neck.axisLength),0.f,available)/span;
        }
        // A negative excursion is a local dimple, never a new attachment.
        f.joinReach=join.x<0?-reach:reach;
        f.joinAmount=std::min(1.f,std::abs(join.x));
        return moving;
    }
};

// Keep the HWND, stored layout and mesh at their final size. Both the optics
// and the vector text use this same uniform transform, including hit testing.
struct Reveal {
    luma::Spring size;
    float anchorX=0,anchorY=0,zoom=1,shiftX=0,shiftY=0;
    void reset(){*this={};}
    void appear(bool replacement){
        reset();
        size.x=replacement?-.065f:-.125f;
        anchorY=replacement?0.f:.55f;
    }
    void resize(bool expanding,bool fromRight){
        reset();
        size.x=expanding?-.105f:.067f;
        anchorX=fromRight?1.f:-1.f;
    }
    // Absolute time keeps the two pages in phase even if a present stalls.
    // The incoming page can coast just past its resting position, then return.
    static constexpr unsigned slideMs=350;
    static float slide(ULONGLONG ms){
        if(ms>=slideMs)return 1;
        luma::Spring page;
        Elastic::advance(page,1.f,float(ms)*.001f,23.f,.775f);
        return page.x;
    }
    bool tick(luma::Frame& f,float dt,bool instant,bool removing,float page=1){
        if(instant){reset();return false;}
        if(removing)anchorX=anchorY=-1.f;
        // Contract towards the minus while held. Releasing outside the badge
        // springs back. A confirmed hide never waits for an animation timer.
        const bool active=Elastic::advance(size,removing?-.09f:0.f,dt,
                                          removing?44.f:27.f,removing?.84f:.60f);
        const float delta=size.x-.048f*page*(1-page);
        zoom=1+delta;
        shiftX=-.5f*f.w*anchorX*size.x;
        shiftY=-.5f*f.h*anchorY*size.x;
        f.cx+=shiftX;f.cy+=shiftY;
        f.w*=zoom;f.h*=zoom;f.radius*=zoom;
        return active;
    }
};
void updateElastic(Card& card,POINT screen);
void releaseElastic(Card& card,bool cancel);
} // namespace widgets

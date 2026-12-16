#include "../src/widgets/Elastic.h"
#include "../src/widgets/WidgetArt.h"
#include "../src/Presentation.h"
#include <cstdio>
#include <cstdlib>

namespace {
void check(bool ok,const char* label){
    if(!ok){
        std::fprintf(stderr,"Elastic: %s\n",label);
        std::exit(1);
    }
}
bool equalWithin(float a,float b){return std::abs(a-b)<.0001f;}
const auto peerWindow=reinterpret_cast<HWND>(UINT_PTR(1));
const RECT square{0,0,168,168},stretched{206,0,374,168};

void contactPath(){
    using namespace widgets;
    auto start=planJoin(square,{182,0,350,168});
    auto pulled=planJoin(square,stretched,&start.own);
    check(start.own.attached&&pulled.own.attached&&pulled.peer.attached,"retain bond");
    check(!planJoin(square,stretched).score,"no attachment from a distance");
    check(pulled.own.reach>start.own.reach*2&&pulled.own.half<start.own.half*.48f,
          "stretch and thin");
    check(!planJoin(square,{209,0,377,168},&pulled.own).score,"snap before clipping");
    check(!planJoin(square,{0,206,168,374},&pulled.own).score,"no bond around a corner");
    check(!planJoin(square,{-206,0,-38,168},&pulled.own).score,"no reversed bond");
    check(!planJoin(square,{206,111,374,279},&pulled.own).score,"break oblique contact");
    auto relaxed=planJoin(square,{194,0,362,168},&pulled.own);
    check(relaxed.own.half>pulled.own.half&&relaxed.own.amount==1,"neck fills back in");
    check(planJoin(square,{194,0,362,168}).own.amount<.6f,"different acquisition threshold");

    // Offset a compact neighbour along a wide pressed card. Match the two
    // deformed tips in desktop coordinates, including the zoom and padding.
    auto offset=planJoin({0,0,350,168},{364,32,532,200});
    auto extended=planJoin({0,0,350,168},{390,32,558,200},&offset.own);
    Elastic active,fixed;
    active.link(extended.own,peerWindow);
    fixed.link(extended.peer,peerWindow);
    luma::Frame a{},b{};
    a.width=402;a.height=b.width=b.height=220;
    b.w=b.h=168;
    for(int i=0;i<=60;++i){
        float zoom=1+.018f*i/60;
        a.w=350*zoom;a.h=168*zoom;
        active.tick(a,1.f/60,false);fixed.tick(b,1.f/60,false);
        const float tipA=175+a.w*.5f+a.joinReach*a.h;
        const float tipB=390-b.joinReach*b.h;
        check(tipA-tipB>5&&tipA<375&&tipB>365,"no pad clipping or open seam");
        check(equalWithin(84+a.joinCentre*a.h,116+b.joinCentre*b.h),"tangent alignment during press");
    }
    active.link(planJoin(square,{0,182,168,350}).own,peerWindow);
    check(!active.join.x&&!active.join.v&&active.neck.y==1,"fresh spring on turn");
    active.reset();
    check(!active.tick(a,.016f,false)&&a.joinAmount==0&&!active.partner,"cancel clears force");
}

void revealPath(){
    using widgets::Reveal;
    for(float dt:{1.f/30,1.f/60,1.f/144}){
        Reveal r;
        luma::Frame rest{},f{};
        rest.w=350;rest.h=168;rest.cx=201;rest.cy=110;rest.radius=27;
        auto settle=[&](bool remove){
            for(int i=0;i<100;++i){
                f=rest;
                if(!r.tick(f,dt,false,remove))return;
            }
            check(false,"reveal failed to stop");
        };
        r.appear(false);f=rest;
        check(r.tick(f,dt,false,false)&&r.zoom<.92f&&f.cy>rest.cy,"reveal from below");
        check(equalWithin(f.w/rest.w,f.h/rest.h)&&equalWithin(f.h/rest.h,f.radius/rest.radius),
              "uniform text and glass geometry");
        settle(false);
        check(r.zoom==1&&f.cx==rest.cx&&f.cy==rest.cy,"reveal returns to exact geometry");
        settle(true);
        check(equalWithin(f.cx-f.w*.5f,26)&&equalWithin(f.cy-f.h*.5f,26)&&r.zoom<.95f,
              "minus pulls towards fixed button");
        settle(false);
        check(r.zoom==1&&f.w==rest.w,"cancelled removal springs back");
        for(bool right:{false,true})for(bool expanding:{false,true}){
            rest.w=expanding?350.f:168.f;rest.cx=26+rest.w*.5f;
            r.resize(expanding,right);
            f=rest;
            check(r.tick(f,dt,false,false)&&(expanding?r.zoom<1:r.zoom>1),"resize direction");
            const float edge=right?.5f:-.5f;
            check(equalWithin(f.cx+f.w*edge,rest.cx+rest.w*edge),"anchored resize");
            check(f.cx-f.w*.5f>0&&f.cx+f.w*.5f<rest.w+52,"resize stays in margin");
            settle(false);
        }
        r.appear(true);f=rest;
        check(!r.tick(f,dt,true,true,.5f)&&r.zoom==1&&f.w==rest.w&&f.cx==rest.cx,
              "reduced motion cancels every reveal");
    }
    float peak=0;
    widgets::PageTurn turn;
    turn.target(0,{},7,1);
    turn.progress=.38f;
    turn.target(7,{},0,-1);
    check(equalWithin(turn.position(),-.38f)&&turn.leaving.size()==1&&
          equalWithin(turn.leaving.front().start,.62f),"reversing a wheel gesture preserves both layers");
    turn.progress=.5f;
    turn.target(0,{},9,1);
    check(turn.leaving.size()==2&&equalWithin(turn.leaving.back().start,-.19f)&&
          equalWithin(turn.leaving.front().start,.81f),"third page starts where the first two left off");
    for(unsigned ms=0;ms<Reveal::slideMs;++ms)peak=std::max(peak,Reveal::slide(ms));
    check(Reveal::slide(0)==0&&peak>1.01f&&peak<1.03f&&Reveal::slide(Reveal::slideMs)==1,
          "bounded page spring settles exactly");
}

void renderProbe(){
    constexpr int size=220;
    const luma::Shape shape{168,168,27,true};
    luma::Renderer gpu(nullptr,true);
    gpu.resize(size,size);
    luma::Pose pose{};
    pose.x=pose.y=110;
    luma::Settings material;
    material.applyPreset(2);
    auto f=pose.snapshot(material,size,size,{0,0,size,size},false,false,shape);
    std::vector<uint32_t> bg(size*size,0xff000000u),out;
    f.view=1; // Normal colours on black make the true optical silhouette visible.
    auto covered=[&](int x,int y){return (out[y*size+x]&0x00ffffff)!=0;};
    gpu.localScene(f,shape,bg,out);
    check(!covered(18,110)&&!covered(201,110)&&covered(110,110),"resting silhouette");
    auto revealFrame=f;
    widgets::Reveal reveal;
    reveal.appear(false);
    reveal.tick(revealFrame,.009f,false,false);
    gpu.localScene(revealFrame,shape,bg,out);
    check(!covered(30,110)&&covered(42,110)&&covered(110,110),"revealing silhouette on GPU");
    f.dragX=.08f;
    gpu.localScene(f,shape,bg,out);
    check(covered(18,110)&&!covered(201,110),"trailing edge on GPU");
    f.dragX=0;
    const auto pair=widgets::planJoin({0,0,168,168},{182,0,350,168});
    for(auto joint:{pair.own,pair.peer}){
        f.joinX=joint.x;f.joinY=joint.y;
        f.joinCentre=joint.centre;f.joinHalf=joint.half;
        f.joinReach=joint.reach;f.joinAmount=joint.amount;
        gpu.localScene(f,shape,bg,out);
        int mid=joint.x>0?201:18;
        check(covered(mid,110)&&!covered(mid,48),"localised contact on GPU");
        auto normal=out[110*size+mid];
        check((normal&255)>240,"no internal vertical rim");
    }
    // Measure actual coverage across the gap, not just the CPU target.
    widgets::Elastic liquid;
    auto crossing=[&](widgets::Joint joint){
        liquid.link(joint,peerWindow);
        for(int i=0;i<40;++i)liquid.tick(f,1.f/60,false);
        gpu.localScene(f,shape,bg,out);
        int x=194+int(std::lround((joint.reach-.018f)*168));
        int pixels=0;
        for(int y=0;y<size;++y){
            pixels+=covered(x,y);
            check(!covered(size-1,y),"host edge stays clear");
        }
        check((out[110*size+x]&255)>240,"stretched seam normal");
        return pixels;
    };
    const int thick=crossing(pair.own);
    const auto pulled=widgets::planJoin(square,stretched,&pair.own);
    const int thin=crossing(pulled.own);
    check(thin>=6&&thin*2<thick,"visible thinning on GPU");
    liquid.release();
    for(int i=0;i<4;++i)liquid.tick(f,1.f/60,false);
    gpu.localScene(f,shape,bg,out);
    check(covered(189,110)&&!covered(192,110)&&!covered(213,110),"retracted lip indents the surface");
    liquid.reset();
    for(int i=1;i<=16;++i){
        liquid.impulse({24*i,0},{},1,16*i);
        liquid.tick(f,1.f/60,false);
    }
    liquid.release();
    for(int i=0;i<5;++i)liquid.tick(f,1.f/60,false);
    gpu.localScene(f,shape,bg,out);
    check(covered(195,110)&&!covered(18,110),"reverse inertia on GPU");
    liquid.reset();liquid.tick(f,.016f,false);
    f.joinAmount=0;f.view=0;
    std::fill(bg.begin(),bg.end(),0xff486a85u);
    gpu.localScene(f,shape,bg,out);
    auto dry=out;
    f.rainTime=.75f;
    gpu.localScene(f,shape,bg,out);
    check(out==dry,"dry weather unchanged with time");
    f.rainAmount=1;
    gpu.localScene(f,shape,bg,out);
    check(out!=dry,"visible rain");
    auto wet=out;
    f.rainTime=1.5f;
    gpu.localScene(f,shape,bg,out);
    check(out!=wet,"moving rain");
    f.highContrast=1;
    gpu.localScene(f,shape,bg,out);
    check(out==dry,"rain disabled for high contrast");
    check(gpu.uploads==1,"unchanged mesh throughout animation");
}
}

int main(){
    using namespace widgets;
    contactPath();
    revealPath();
    const RECT compact{0,0,168,168},wideBody{182,0,532,168};
    const auto pair=planJoin(compact,wideBody);
    check(pair.own.x==1&&pair.peer.x==-1&&pair.own.y==0&&pair.peer.y==0,"opposite sides");
    check(pair.own.amount==1&&pair.peer.amount==1,"grid gap pulls both");
    check(pair.own.reach*168>7&&pair.own.reach*168<23,"contact inside padding");
    check(planJoin(wideBody,compact).own.x==-1,"reverse");
    const auto above=planJoin({-550,-360,-200,-192},{-368,-178,-200,-10});
    check(above.own.y==1&&above.peer.y==-1,"negative monitor origin");
    check(equalWithin(-375+168*above.own.centre,-284+168*above.peer.centre),"shared centre");
    check(equalWithin(above.own.half,above.peer.half)&&above.peer.half>.2f,"matching width");
    const auto scaled=planJoin({0,0,252,252},{273,0,798,252});
    check(equalWithin(scaled.own.reach,pair.own.reach),"DPI invariance");
    check(planJoin(compact,{182,170,350,338}).score==0,"no diagonal");
    check(planJoin(compact,{40,40,208,208}).score==0,"no stack");
    check(planJoin(compact,{202,0,370,168}).score==0,"no distant neighbour");
    const auto distant=planJoin(compact,{194,0,362,168});
    check(distant.own.amount>0&&distant.own.amount<1,"gradual falloff");

    for(float dt:{1.f/30,1.f/60,1.f/144}){
        luma::Frame f{};
        Elastic e;
        auto peer=peerWindow;
        auto settle=[&]{
            for(int i=0;i<120;++i)if(!e.tick(f,dt,false))return;
            check(false,"animation never settled");
        };
        check(!e.tick(f,dt,false),"idle");
        e.impulse({12,16},{0,0},1,100);
        check(e.tick(f,dt,false)&&f.dragX>0&&f.dragY>0,"drag vector");
        for(unsigned i=1;i<20;i++){
            e.impulse({LONG(i)*200,0},{0,0},1,100+10*i);
            e.tick(f,dt,false);
            check(std::hypot(f.dragX,f.dragY)<.086f,"bounded velocity");
        }
        e.link(pair.own,peer);
        check(e.tick(f,dt,false)&&f.joinAmount>0&&f.joinAmount<1,"continuous pull");
        settle();
        check(f.joinAmount==1&&f.dragX==0&&f.dragY==0,"held contact stops redrawing");
        e.link({},nullptr);
        check(e.tick(f,dt,false)&&f.joinAmount>0&&f.joinAmount<1&&f.joinX==1,"release");
        float dent=0;
        for(int i=0;i<int(.16f/dt);++i){
            e.tick(f,dt,false);
            dent=std::min(dent,f.joinReach*f.joinAmount);
        }
        check(dent<-.006f&&dent>-.014f,"single restrained edge recoil");
        settle();
        check(f.joinAmount==0,"restored");
        e.link(pair.own,peer);
        settle();
        e.release();
        settle();
        check(!e.partner&&!e.sampleTime&&f.joinAmount==0,"drop");
        e.link(pair.own,peer);
        e.impulse({150,0},{0,0},1,100);
        e.tick(f,dt,false);
        check(!e.tick(f,dt,true)&&!e.partner&&f.dragX==0&&f.joinAmount==0,"reduced motion");
        for(bool release:{false,true}){
            e.reset();
            for(int i=1;i<=int(.24f/dt);++i){
                e.impulse({LONG(1300*dt*i),0},{},1,ULONGLONG(1000*dt*i));
                e.tick(f,dt,false);
            }
            check(f.dragX>.06f,"inertial lag");
            if(release)e.release();
            float rebound=0;
            for(int i=0;i<int(.19f/dt);++i){
                e.tick(f,dt,false);
                rebound=std::min(rebound,f.dragX);
            }
            check(rebound<-.010f&&rebound>-.022f,"abrupt stop reverses smoothly");
            settle();
            check(f.dragX==0&&f.dragY==0,"inertia stops at rest");
        }
    }
    renderProbe();
    std::puts("Elastic motion, idle, D3D11 WARP contact and rain checks passed.");
}

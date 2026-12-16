#include "Atmosphere.h"
#include "DepthMotion.h"
#include <cstdio>
#include <cstdlib>
using namespace widgets;

namespace {
void verify(bool ok,const char* what){
    if(!ok){std::fprintf(stderr,"Atmosphere: %s\n",what);std::exit(1);}
}
void mapping(){
    WeatherView v;
    verify(forecastLayer(v).sky==Sky::None,"missing data");
    v.valid=true;
    auto expect=[&](std::initializer_list<int> codes,Sky sky){
        for(int code:codes){
            v.code=code;
            for(bool daylight:{true,false}){
                v.day=daylight;
                auto a=forecastLayer(v);
                verify(a.sky==sky&&a.day==v.day,"forecast routing");
                verify(a.period(false)>=50&&a.period(true)>=50,"animation rate limit");
                verify((a.rain()>0)==(sky==Sky::Rain||sky==Sky::Storm),"precipitation");
            }
        }
    };
    expect({0,1},Sky::Sun);
    expect({2,3},Sky::Cloud);
    expect({45,48},Sky::Fog);
    expect({51,53,55,56,57,61,63,65,66,67,80,81,82},Sky::Rain);
    expect({71,73,75,77,85,86},Sky::Snow);
    expect({95,96,97,99},Sky::Storm);
    v.code=100;
    verify(forecastLayer(v).sky==Sky::None,"unknown code");
}
void lighting(){
    WeatherView v;
    luma::Frame f{};
    v.day=false;
    weatherLight(f,v,1000);
    verify(f.weatherDay==0 && f.solarArc==0,"polar night fallback");
    v.sunrise=6*60;v.sunset=18*60;v.localMinute=5*60+45;v.sampledAt=1000;
    auto advance=[&](int minutes){
        weatherLight(f,v,1000+ULONGLONG(minutes)*60000);
    };
    advance(0);
    verify(f.weatherDay>0 && f.weatherDay<.5f,"dawn begins before sunrise");
    advance(15);
    verify(f.weatherDay==.5f && f.solarArc==-1,"sunrise edge");
    advance(15+6*60);
    verify(f.weatherDay==1 && f.solarArc==0,"solar noon");
    advance(15+12*60);
    verify(f.weatherDay==.5f && f.solarArc==1,"sunset edge");
    advance(15+18*60);
    verify(f.weatherDay==0 && f.solarArc==0,"city midnight");
    v.localMinute=12*60;
    f.weatherKind=float(Sky::Snow);
    v.temp=-2;advance(0);
    verify(f.rainAmount==0,"dry cold powder");
    v.temp=0;advance(0);
    verify(f.rainAmount>0 && f.rainAmount<1,"sunlit thaw");
    v.temp=3;advance(0);
    verify(f.rainAmount==1,"liquid fraction bounded");
    v.sunrise=5;v.sunset=23*60+55;v.localMinute=23*60+59;
    advance(0);
    float before=f.weatherDay;
    advance(2);
    verify(std::abs(before-f.weatherDay)<.001f,"twilight continuity over midnight");
}
void response(){
    luma::Frame f{};
    f.w=350;f.h=168;f.cx=200;f.cy=100;f.tx=65;f.ty=40;f.hover=1;f.pressure=1;
    DepthMotion depth;
    auto settle=[&]{
        for(int i=0;i<120;i++)if(!depth.update(f,1.f/60,false,false))return;
        verify(false,"parallax should return to idle");
    };
    settle();
    verify(depth.shiftX>2&&depth.shiftX<3.2f&&depth.shiftY>1,"left-hand press");
    f.tx=335;
    settle();
    verify(depth.shiftX<-2,"opposite hand");
    f.pressure=f.hover=0;
    settle();
    verify(!depth.shiftX&&!depth.shiftY,"release at rest");
    f.hover=f.pressure=1;
    settle();
    luma::Frame reduced{};
    verify(!depth.update(reduced,.016f,true,false)&&!depth.shiftX&&!depth.shiftY,"reduced motion");
    Condensation film;
    for(int i=0;i<200;i++)film.trace(float(i),float(i%5),100+i);
    verify(film.count==12,"bounded path");
    film.end();
    film.trace(-40,0,300);
    verify(film.path[11].x0==-40,"disconnected strokes");
    film.submit(f,2400);
    verify(f.weatherPad==12&&f.wipeWeights[11]<1&&f.wipeWeights[11]>0,"partial recovery");
    film.submit(f,4300);
    verify(!film.count&&!f.weatherPad,"recondensation");
    verify(!film.trace(-40,0,4350)&&!film.count,"stationary input after evaporation");
    film.end();
    verify(film.trace(-40,0,4400),"new visit to same point");
    for(ULONGLONG ms=4401;ms<9500;ms+=16){
        verify(!film.trace(-40,0,ms),"repeated input should not invalidate");
        film.submit(f,ms);
    }
    verify(!film.count&&!f.weatherPad,"stationary cursor permits recondensation");
}
void optics(bool compact){
    const int s=compact?1:2,w=(compact?220:402)*s,h=220*s;
    const luma::Shape shape{compact?168.f:350.f,168,27,true};
    luma::Renderer gpu(nullptr,true);
    gpu.resize(w,h);
    luma::Pose pose{};
    pose.x=w*.5f;pose.y=h*.5f;pose.scale=float(s);
    luma::Settings mat;mat.applyPreset(2);
    std::vector<uint32_t> wall(w*h),base,out;
    for(int y=0;y<h;y++)for(int x=0;x<w;x++){
        const auto channel=(compact?180:45)+(x/25+y/32)%2*35;
        wall[y*w+x]=0xff000000u|channel*0x10101u;
    }
    auto clean=pose.snapshot(mat,w,h,{0,0,w,h},false,false,shape);
    gpu.localScene(clean,shape,wall,base);
    for(int sky=1;sky<=7;sky++){
        auto f=clean;
        f.weatherKind=float(sky==7?1:sky);
        f.weatherDay=sky==7?0.f:1.f;
        f.weatherStrength=1;f.rainSeed=3;
        f.rainTime=3.4f;
        gpu.localScene(f,shape,wall,out);
        verify(out!=base,"missing weather layer");
        const auto sample=out;
        if(sky==1){
            auto dusk=f;dusk.weatherDay=.5f;dusk.solarArc=1;
            gpu.localScene(dusk,shape,wall,out);
            verify(sample!=out,"dusk color");
            const auto evening=out;
            dusk.solarArc=-1;
            gpu.localScene(dusk,shape,wall,out);
            verify(out!=evening,"opposite dawn and dusk directions");
        }
        if(sky==4){
            auto melt=f;melt.rainAmount=1.f;
            gpu.localScene(melt,shape,wall,out);
            verify(out!=sample,"warm snow should melt");
        }
        if(sky==6){
            const int mid=h/2*w+w/2;
            Condensation film;
            film.trace(-46,0,0);film.trace(40,0,90);
            film.submit(f,100);
            gpu.localScene(f,shape,wall,out);
            verify(out[mid]==base[mid],"wipe should reveal original refraction");
            film.submit(f,4090);
            gpu.localScene(f,shape,wall,out);
            verify(sample==out,"fog should fully recover");
        }
        f.rainTime=7;
        gpu.localScene(f,shape,wall,out);
        verify(sample!=out,"time independent weather");
        f.highContrast=1;
        auto control=clean;control.highContrast=1;
        gpu.localScene(f,shape,wall,out);
        std::vector<uint32_t> plain;
        gpu.localScene(control,shape,wall,plain);
        verify(plain==out,"weather in high contrast");
    }
    // With no pressure, both textured and solid glass must be pixel-identical
    // under the pointer, including off-centre positions close to the rim.
    for(bool unavailable:{false,true}){
        pose.motion.light.x=0;
        auto rest=pose.snapshot(mat,w,h,{0,0,w,h},false,unavailable,shape);
        gpu.localScene(rest,shape,wall,base);
        pose.motion.light.x=1;
        for(float x:{-.41f,0.f,.41f}){
            pose.dx=x*rest.w;pose.dy=-.08f*rest.h;
            auto moved=pose.snapshot(mat,w,h,{0,0,w,h},false,unavailable,shape);
            gpu.localScene(moved,shape,wall,out);
            verify(out==base,"hover must not change glass lighting");
        }
        pose.motion.force.x=1;
        auto pressed=pose.snapshot(mat,w,h,{0,0,w,h},false,unavailable,shape);
        gpu.localScene(pressed,shape,wall,out);
        verify(out!=base,"press must still deform the surface");
        pose.motion.force.x=0;
    }
    verify(gpu.uploads==1,"mesh reuploaded");
}
}
int main(){
    mapping();lighting();response();optics(true);optics(false);
    std::puts("Atmosphere, condensation, static light and press parallax passed.");
}

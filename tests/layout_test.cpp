#include "DockLayout.h"
#include <array>
#include <cstdio>
#include <numeric>
using namespace dock;
int main(){
    int n=0;
    constexpr int legacy[]={82,100,120};
    for(int size=0;size<3;size++)if(iconPercent(size,0)!=legacy[size])return 13;
    std::array<int,72> choices{};
    std::iota(choices.begin()+1,choices.end(),70); // Preset sentinel 0, then each allowed percentage.
    for(auto dpi:{96,120,144,192}){
        for(int size=0;size<3;size++)for(int percent:choices){
          const bool preset=percent==0;
          if(!preset&&iconPercent(size,percent)!=percent)return 14;
          const float requested=dpi/96.f*((preset?legacy[size]:percent)/100.f);
          for(int pins=0;pins<=MaxPins;pins++){
            Layout l;
            const RECT work{-1920,-80,0,1000};
            if(preset) l.measure(work,dpi,pins,size);
            else l.measure(work,dpi,pins,size,percent);
            if(l.scale>requested+.0001f||(pins<=6&&std::abs(l.scale-requested)>.0001f))return 15;
            if(l.width-2*l.px(border)>1920-2*l.px(gap))return 16;
            auto p=l.position(.5,1);
            if(p.y+l.height-l.px(border)!=1000-l.px(gap))return 1;
            if(l.glass.width>l.glass.height*32)return 2;
            luma::Pose pose;pose.x=l.midX();pose.y=l.midY();pose.scale=l.scale;
            for(int i=0;i<pins;i++)
                if(l.target({long(l.slot(i)),long(l.midY())},pose)!=i)return 3;
            auto button=[&](float x,float dy=0.f){
                return l.target({std::lround(x),std::lround(l.midY()+dy*l.scale)},pose);
            };
            if(button(l.slot(0))!=0||button(l.gearX())!=std::max(1,pins))return 9;
            if(button(l.gearX()-26*l.scale)!=-1||button(l.midX(),30)!=-1)return 10;
            if(l.insertion(l.gearX())!=pins||l.nearest(l.gearX())!=pins-1)return 11;
            if(std::abs(l.buttonX(l.gearIndex())-l.gearX())>.001f)return 12;
            luma::Settings settings;
            auto frame=pose.snapshot(settings,l.width,l.height,{-1920-p.x,-80-p.y,-p.x,1080-p.y},true,false,l.glass);
            if(std::abs(frame.w-l.scale*l.glass.width)>.001)return 4;
            if(std::abs((frame.u+pose.x*frame.sx)*1920-1920-p.x-pose.x)>.001f)return 5;
            ++n;
          }
        }
    }
    for(int i=0;i<7;i++)for(int j=0;j<7;j++){
        std::vector<int> list={0,1,2,3,4,5,6};
        reorder(list,i,j);
        for(int k=0;k<7;k++)if(list[previewSlot(k,i,j)]!=k)return 6;
    }
    Snap s;
    if(s.adjust(0,-18,2175,1.5f,true)!=-18)return 8;
    s={};
    if(s.adjust(109,100,500,1,true)!=100 || s.adjust(116,100,500,1,true)!=100 ||
       s.adjust(123,100,500,1,true)!=123 || s.adjust(298,100,500,1,true)!=300)return 7;
    std::printf("%d layouts from 70 to 140 percent plus presets, settings button, 49 reorder previews, snap hysteresis OK\n",n);
}

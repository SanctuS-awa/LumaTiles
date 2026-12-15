#include "Layout.h"
#include <iostream>
using namespace widgets;
int main(){
    static_assert(minZoom==75 && maxZoom==130);
    static_assert(zoomPresets==std::array<int,3>{85,100,115});
    int cases=0;
    for(auto dpi:{96,120,144,192}) for(int z=minZoom;z<=maxZoom;++z){
        RECT area{-1920,40,0,1040};
        Layout a=measure(area,dpi,z,0),b=measure(area,dpi,z,2);
        POINT one=a.position(0,{}),two=a.position(1,{}),three=b.position(2,{});
        if(one.y!=two.y||one.x!=three.x || std::abs(two.x+a.w-three.x-b.w)>1 ||
           std::abs(two.x-one.x-(three.y-one.y))>1 || three.y+b.h>area.bottom)return 1;
        Slot s; a.remember(one,s,L"monitor");
        auto p=a.position(0,s); if(p.x!=one.x||p.y!=one.y)return 2;
        auto q=a.snap({two.x-3,two.y+2},{a.rect(one),RECT{},RECT{}});
        if(std::abs(q.x-two.x)>1||q.y!=two.y)return 3;
        auto edge=a.limit({5200,-400});if(edge.x+a.w!=0||edge.y!=40)return 4;
        Layout weather=measure(area,dpi,z,3);
        auto four=weather.position(3,{});
        if(four.x!=three.x||four.y-three.y!=three.y-one.y||four.y+weather.h>area.bottom||
           weather.w!=b.w||weather.h!=b.h)return 5;
        // At high DPI the full group can be capped by the work area. On a
        // large display each requested 1% step must remain distinguishable.
        RECT large{-3840,0,0,2160};
        auto full=measure(large,dpi,z,0);
        const float expected=dpi/96.f*z/100.f;
        if(std::abs(full.scale-expected)>.00001f || a.scale>full.scale+.00001f)return 6;
        if(z>minZoom && full.w<=measure(large,dpi,z-1,0).w)return 7;
        const auto anchor=full.position(0,s);
        if(std::abs(anchor.x-large.left-s.x*full.xRange())>.501 ||
           std::abs(anchor.y-large.top-s.y*full.yRange())>.501)return 8;
        ++cases;
    }
    std::cout<<cases<<" layout cases passed\n";
}

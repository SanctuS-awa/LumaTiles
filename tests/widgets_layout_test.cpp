#include "Layout.h"
#include <iostream>
using namespace widgets;
namespace {
bool fits(RECT area,int dpi,int zoom,RECT dock,unsigned widths=6,bool musicVisible=true){
    State state;
    state.zoom=zoom;
    state.slots[int(Kind::Music)].visible=musicVisible;
    for(int k=1;k<=3;++k)state.doubleWidth[k]=bool(widths&(1u<<(k-1)));
    std::array<RECT,cardCount> cards{};
    for(int i=0;i<cardCount;++i){
        if(!state.slots[i].visible)continue;
        auto layout=measure(area,dpi,state,Kind(i));
        if(layout.w!=px(layout.scale*(state.isWide(Kind(i))?wide:side))||
           layout.h!=px(layout.scale*side))return false;
        auto origin=layout.position(i,{});
        origin=layout.available(origin,cards,dock);
        auto body=layout.rect(origin);
        RECT overlap{};
        if(body.left<area.left || body.right>area.right || body.top<area.top || body.bottom>area.bottom)
            return false;
        if(IntersectRect(&overlap,&body,&dock))return false;
        for(int j=0;j<i;++j)if(IntersectRect(&overlap,&body,&cards[j]))return false;
        cards[i]=body;
    }
    if(!(widths&6)&&IsRectEmpty(&dock)){
        if(cards[2].top!=cards[3].top||cards[2].right>=cards[3].left)return false;
        if(std::abs(cards[2].left-cards[4].left)>1&&musicVisible&&cards[4].top>cards[3].top)return false;
    }
    return true;
}
}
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
        for(auto work:{area,large,RECT{0,0,1366,720},RECT{0,0,1024,720},RECT{0,0,768,1024},RECT{-600,-1350,0,0}}){
            for(unsigned mask=0;mask<8;++mask)for(bool musicVisible:{true,false}){
                if(!fits(work,dpi,z,{},mask,musicVisible)){
                    std::cerr<<"Grid failed at "<<(work.right-work.left)<<"x"<<(work.bottom-work.top)
                             <<" dpi="<<dpi<<" zoom="<<z<<" widths="<<mask<<" music="<<musicVisible<<'\n';
                    return 9;
                }
            }
        }
        // Floating Dock occupying the normal third row and a wide Dock at the bottom.
        if(!fits(area,dpi,z,weather.rect(four)) || !fits(area,dpi,z,{-1600,904,-320,1040}))return 10;
        auto music=measure(area,dpi,z,4);
        if(music.w!=b.w||music.h!=b.h)return 11;
        Slot musicSlot;
        music.remember({-1200,310},musicSlot,L"music display");
        auto saved=music.position(4,musicSlot);
        if(saved.x!=-1200||saved.y!=310)return 12;
        ++cases;
    }
    auto small=measure({0,0,1366,720},144,100,4);
    auto music=small.position(4,{});
    auto clock=small.position(0,{});
    if(music.x+small.w>=clock.x || music.y!=clock.y)return 13;
    auto big=measure({0,0,2560,1440},144,100,4);
    if(big.position(4,{}).y<=big.position(3,{}).y+big.h)return 14;
    if(measure({0,0,768,1024},144,100,0,false).scale!=1.5f)return 15;
    State changed;
    changed.doubleWidth.fill(true);
    const RECT area{0,0,1920,1080};
    auto square=measure(area,96,changed,Kind::Clock);
    auto calendar=measure(area,96,changed,Kind::Calendar);
    if(square.w!=side||calendar.w!=wide||square.position(0,{}).x+side+gap!=calendar.position(1,{}).x)return 16;
    changed.doubleWidth.fill(false);
    if(measure(area,96,changed,Kind::Music).w!=wide)return 17;
    // Expanding a card next to a user-placed sibling finds a nearby free
    // location. Its saved, normalized anchor reproduces that location.
    const POINT start{900,180};
    std::array<RECT,cardCount> others{};
    others[0]=square.rect({start.x+side+gap,start.y});
    auto expanded=calendar.available(start,others,{});
    RECT overlap{},body=calendar.rect(expanded);
    if(IntersectRect(&overlap,&body,&others[0]))return 18;
    Slot saved;
    calendar.remember(expanded,saved,L"test display");
    auto restored=calendar.position(1,saved);
    if(restored.x!=expanded.x||restored.y!=expanded.y)return 19;
    std::cout<<cases<<" layout cases passed\n";
}

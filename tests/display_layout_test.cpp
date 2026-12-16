#include "DisplayLayout.h"
#include "FixedStacks.h"
#include <iostream>

using namespace widgets;
using Screen=std::vector<display::Placement>;
#define CHECK(...) do { if(!(__VA_ARGS__)){std::cerr<<"Failed at "<<__LINE__<<": "<<#__VA_ARGS__<<'\n';return 1;} } while(false)

namespace {
// Synthetic work areas only. No monitor enumeration, display APIs or HWNDs.
Screen project(const State& state,RECT area,int dpi,std::wstring_view only={}){
    Screen result;
    for(int id=0;id<cardCount+int(state.extras.size());++id){
        const auto& slot=state.slot(id);
        if(!slot.visible||(!only.empty()&&only!=slot.monitor))continue;
        auto l=measure(area,dpi,state,state.kindAt(id));
        l.w=px(l.scale*(state.wideAt(id)?wide:side));
        const auto pos=slot.placed?l.position(int(state.kindAt(id)),slot):l.fixedPosition(id,state);
        result.push_back({id,l,pos});
    }
    return result;
}
bool same(const Screen& a,const Screen& b){
    if(a.size()!=b.size())return false;
    for(size_t i=0;i<a.size();++i){
        const auto& l=a[i].layout;
        const auto& r=b[i].layout;
        if(l.scale!=r.scale||l.w!=r.w||l.h!=r.h||l.pad!=r.pad||
           a[i].pos.x!=b[i].pos.x||a[i].pos.y!=b[i].pos.y)return false;
    }
    return true;
}
bool clear(const Screen& cards,RECT dock={}){
    std::vector<RECT> bodies;
    for(const auto& card:cards){
        const auto& l=card.layout;
        const auto r=l.rect(card.pos);
        if(l.scale!=cards.front().layout.scale||l.h!=px(l.scale*side)||l.pad!=px(l.scale*margin))return false;
        if(r.left<l.work.left||r.right>l.work.right||r.top<l.work.top||r.bottom>l.work.bottom)return false;
        RECT hit{};
        if(IntersectRect(&hit,&r,&dock))return false;
        for(const auto& other:bodies)if(IntersectRect(&hit,&r,&other))return false;
        bodies.push_back(r);
    }
    return true;
}
}

int main(){
    State s;
    useFixedStacks(s);
    s.slot(5).visible=true;
    s.extras[0].wideCard=s.extras[1].wideCard=true;
    const RECT primary{0,48,2560,1440},external{-1920,-120,0,920};
    s.slot(0)={true,true,L"external",1,0};
    s.slot(1)={true,true,L"primary",1,0};
    s.slot(3)={true,true,L"external",0,1};
    s.slot(4)={true,true,L"primary",1,1};
    s.slot(5)={true,true,L"external",0,0};
    const auto externalHome=project(s,external,120,L"external");
    const auto primaryHome=project(s,primary,144,L"primary");
    const auto saved=s.capture(L"home");
    CHECK(clear(externalHome)&&clear(primaryHome));
    // Resize from settings and the edit badge share this guard. An
    // undisplaced visitor is still bound to its missing monitor.
    CHECK(!externalHome.front().layout.preserveAnchor(s.slot(0),L"external"));
    CHECK(externalHome.front().layout.preserveAnchor(s.slot(0),L"primary"));
    auto shifted=primaryHome;
    const auto obstacle=shifted.front().layout.rect(shifted.front().pos);
    CHECK(display::fit(shifted,s,L"primary",obstacle)&&clear(shifted,obstacle));
    CHECK(shifted.front().layout.scale==primaryHome.front().layout.scale);
    CHECK(shifted.front().layout.preserveAnchor(s.slot(1),L"primary"));
    CHECK(!shifted.back().layout.preserveAnchor(s.slot(4),L"primary"));
    for(int cycle=0;cycle<20;++cycle){
        auto merged=project(s,primary,144);
        CHECK(display::fit(merged,s,L"primary",{})&&clear(merged));
        // Clock is first by index but loses the contested corner to the
        // calendar that actually belongs to this display.
        CHECK(merged.front().layout.temporary);
        CHECK(same({merged[1],merged[3]},primaryHome));
        auto back=project(s,external,120,L"external");
        auto main=project(s,primary,144,L"primary");
        CHECK(display::fit(back,s,L"external",{})&&same(back,externalHome));
        CHECK(display::fit(main,s,L"primary",{})&&same(main,primaryHome));
        CHECK(s.capture(L"home")==saved);
    }

    // High DPI, very little work area and a centered Dock. A user-requested
    // size change should fail cleanly, a transient screen change should fit.
    const RECT tiny{0,0,480,690},bar{12,560,468,690};
    auto dense=project(s,tiny,192);
    const auto original=dense;
    CHECK(!display::fit(dense,s,L"primary",bar,false)&&same(dense,original));
    CHECK(display::fit(dense,s,L"primary",bar)&&clear(dense,bar));
    CHECK(dense.front().layout.scale<original.front().layout.scale);
    for(const auto& card:dense)CHECK(card.layout.preserveAnchor(s.slot(card.index),L"primary"));
    CHECK(s.capture(L"home")==saved);
    auto blocked=original;
    CHECK(!display::fit(blocked,s,L"primary",tiny)&&same(blocked,original));
    auto invalid=project(s,{},96);
    CHECK(!display::fit(invalid,s,L"primary",{}));
    // A different front page of the clock stack owns the identical cell.
    s.stacks[0].active=1;
    s.slot(7)=s.slot(0);
    s.slot(0).visible=false;
    auto flipped=project(s,tiny,192);
    CHECK(display::fit(flipped,s,L"primary",bar)&&same(flipped,dense));

    int cases=0;
    for(RECT area:{primary,external,RECT{40,0,1280,680},RECT{0,-1920,1080,-48},tiny})
    for(int dpi:{96,120,144,192,240})for(int zoom:{minZoom,100,maxZoom})for(bool pinned:{false,true}){
        s.apply(saved);
        s.zoom=zoom;
        if(!pinned)for(auto& slot:s.slots)slot.placed=false;
        const auto before=s.capture(L"test");
        const LONG mid=(area.left+area.right)/2;
        const RECT dock{mid-180,area.bottom-100,mid+180,area.bottom};
        auto screen=project(s,area,dpi);
        auto reversed=screen;
        std::reverse(reversed.begin(),reversed.end());
        CHECK(display::fit(screen,s,L"primary",dock)&&clear(screen,dock));
        CHECK(display::fit(reversed,s,L"primary",dock)&&same(screen,reversed));
        CHECK(s.capture(L"test")==before);
        ++cases;
    }
    std::cout<<cases<<" work area/DPI/zoom cases and 20 reconnect cycles passed\n";
}

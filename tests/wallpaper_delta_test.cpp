#include "WallpaperDelta.h"
#include <cstdio>

#define CHECK(x) do{if(!(x)){std::printf("failed: line %d\n",__LINE__);return 1;}}while(false)
int main(){
    constexpr int w=409,h=213;
    RECT screen{-384,-200,-384+w,-200+h};
    std::array<RECT,5> areas{{
        {-383,-199,-350,-150},{-366,-195,-320,-160},{0,-8,25,13},{},{}
    }};
    auto pixel=[](int x,int y){return size_t(y)*w+x;};
    std::vector<std::uint32_t> image(w*h,0xff204060u);
    dock::WallpaperHistory history;
    auto sample=[&]{return history.compare(image.data(),screen,areas);};
    auto first=sample();
    CHECK(first.redraw==7 && first.regions.size()==2 && !first.animated);
    for(int i=0;i<12;i++)CHECK(!sample().redraw);
    image[pixel(136,70)]^=1;
    CHECK(!sample().redraw);
    image.front()^=1;
    auto one=sample();
    CHECK(one.redraw==3 && !one.animated && one.regions.size()==1);
    CHECK(!sample().redraw);
    image.back()^=1;
    auto last=sample();
    CHECK(last.redraw==4 && last.regions.size()==1 && last.regions[0].bottom==screen.bottom);
    // Same surface, same monitor, no messages or file changes, new scene.
    std::fill(image.begin(),image.end(),0xff8090a0u);
    auto switched=sample();
    CHECK(switched.redraw==7 && switched.animated);
    CHECK(switched.regions.size()==1 && EqualRect(&switched.regions[0],&screen));
    CHECK(sample().regions.empty());
    areas[4]={-280,-186,-244,-150};
    CHECK(sample().redraw==16);
    history.reset();
    CHECK(sample().redraw==23);
    CHECK(!sample().redraw);
    dock::WallpaperCadence speed,eco;
    CHECK(speed.interval(0,true,true,5)==80);
    CHECK(eco.interval(1,true,true,5)>80);
    for(int i=0;i<12;++i)speed.interval(0,false,false,0);
    CHECK(speed.interval(0,false,false,0)==1250);
    CHECK(speed.interval(0,true,true,5)==80);
    CHECK(speed.interval(0,true,true,52)>=260);
    std::puts("PASS unchanged, outside, overlap, single-pixel, silent scene replacement, movement, adaptive rate");
}

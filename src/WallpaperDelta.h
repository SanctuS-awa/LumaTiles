#pragma once
#include <windows.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

namespace dock {
struct WallpaperDelta {
    // Window 0 = Dock. Remaining bits are widget IDs plus one.
    unsigned redraw{};
    bool animated=false;
    std::vector<RECT> regions;
};

// Work in screen pixels. Keep only a signature and a sparse RGB sample
// per tile, never a second full bitmap. Exact changes cause an upload,
// while the magnitude of the sampled motion controls the next deadline.
class WallpaperHistory {
    static constexpr int tile=96;
    struct Stamp {
        std::uint64_t hash{};
        std::array<std::uint32_t,64> samples{};
        bool valid=false;
    };
    RECT screen{};
    std::vector<Stamp> history;
    std::array<std::uint32_t,16*10> scene{};
    bool sceneChanged(const std::uint32_t* p,int width,int height,bool first){
        unsigned count=0;
        for(int y=0;y<10;++y)for(int x=0;x<16;++x){
            const auto next=p[((2*y+1)*height/20)*width+(2*x+1)*width/32];
            auto& old=scene[y*16+x];
            int difference=0;
            for(int k=0;k<24;k+=8)
                difference+=std::abs(int((next>>k)&255)-int((old>>k)&255));
            count+=difference>=100;
            old=next;
        }
        return !first && count>=scene.size()/3;
    }

    static std::uint64_t fingerprint(const std::uint32_t* p,int stride,int w,int h){
        using Word=std::uint64_t;
        Word a=0x9e3779b185ebca87ULL,b=0xc2b2ae3d27d4eb4fULL;
        for(int y=0;y<h;++y){
            const auto* row=p+y*stride;
            int x=0;
            for(;x+4<=w;x+=4){
                Word pair[2];
                std::memcpy(pair,row+x,sizeof(pair));
                a=std::rotl(a^pair[0],23)*0x9e3779b185ebca87ULL;
                b=std::rotl(b^pair[1],29)*0xc2b2ae3d27d4eb4fULL;
            }
            for(;x<w;++x)a=std::rotl(a^row[x],23)*0x9e3779b185ebca87ULL;
        }
        return a^std::rotl(b,33);
    }
    static bool motion(Stamp& old,const std::uint32_t* p,int stride,int w,int h){
        int mobile=0;
        for(int y=0;y<8;++y)for(int x=0;x<8;++x){
            auto& s=old.samples[y*8+x];
            const auto next=p[((2*y+1)*h/16)*stride+(2*x+1)*w/16];
            int distance=0;
            for(int channel=0;channel<24;channel+=8)
                distance+=std::abs(int((next>>channel)&255)-int((s>>channel)&255));
            if(distance>=9)++mobile;
            s=next;
        }
        return old.valid && mobile>=3;
    }
public:
    void reset(){history.clear();}
    WallpaperDelta compare(const std::uint32_t* pixels,RECT bounds,std::span<const RECT> areas){
        WallpaperDelta delta;
        const int width=bounds.right-bounds.left,height=bounds.bottom-bounds.top;
        if(!pixels||width<=0||height<=0||areas.size()>32)return delta;
        const int cols=(width+tile-1)/tile,rows=(height+tile-1)/tile;
        const bool first=history.empty()||!EqualRect(&screen,&bounds);
        const bool cut=sceneChanged(pixels,width,height,first);
        if(first){
            screen=bounds;
            history.assign(size_t(rows)*cols,Stamp{});
        }
        for(int j=0;j<rows;++j){
            for(int i=0;i<cols;++i){
                auto& saved=history[j*cols+i];
                int x=i*tile,y=j*tile,w=std::min(tile,width-x),h=std::min(tile,height-y);
                RECT box{screen.left+x,screen.top+y,screen.left+x+w,screen.top+y+h};
                unsigned interested=0;
                for(size_t k=0;k<areas.size();++k){
                    RECT clip{};
                    if(IntersectRect(&clip,&box,&areas[k]))interested|=1u<<k;
                }
                if(!interested){saved.valid=false;continue;}
                const auto* origin=pixels+size_t(y)*width+x;
                auto hash=fingerprint(origin,width,w,h);
                if(saved.valid&&saved.hash==hash)continue;
                delta.animated|=motion(saved,origin,width,w,h);
                saved.valid=true;
                saved.hash=hash;
                delta.redraw|=interested;
                // Coalesce adjacent changes on a scanline. A tile is
                // uploaded once even when two glass footprints overlap.
                if(!delta.regions.empty()&&delta.regions.back().top==box.top&&
                   delta.regions.back().right==box.left)delta.regions.back().right=box.right;
                else delta.regions.push_back(box);
            }
        }
        // On a scene cut refresh the areas beyond the current footprints
        // too. Dragging a lens must not briefly expose the previous scene.
        if(cut&&delta.redraw)delta.regions.assign(1,bounds);
        return delta;
    }
};

class WallpaperCadence {
    unsigned quiet=0,coast=0;
public:
    // Delays include read time. Expensive reads automatically lower the cap.
    unsigned interval(int mode,bool changed,bool animated,unsigned costMs){
        const bool eco=mode==1;
        if(animated)coast=3;
        else if(coast)--coast;
        if(changed)quiet=0;
        else quiet=std::min(quiet+1,4u);
        constexpr unsigned autoPause[]={260,340,550,850,1250};
        constexpr unsigned ecoPause[]={850,1100,1500,2100,2800};
        const unsigned base=coast?(eco?400:80):(eco?ecoPause[quiet]:autoPause[quiet]);
        return std::max(base,std::min(2200u,costMs*(eco?10u:5u)));
    }
};
} // namespace dock

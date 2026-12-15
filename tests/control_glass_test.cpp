// A private WARP target. No windows, desktop images or capture devices.
#include "ControlGlass.h"
#include "Renderer.h"
#include "Settings.h"
#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {
using Image = std::vector<std::uint32_t>;
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

Image pattern(int w, int h, bool alternate) {
    Image result(size_t(w) * h);
    for (int y=0; y<h; ++y) for (int x=0; x<w; ++x) {
        // Asymmetric diagonals expose swapped axes, BGRA and row-pitch errors.
        result[size_t(y)*w+x] = alternate
            ? ((5*x + 2*y) % 89 < 51 ? 0xff703cd5u : 0xffdce9ffu)
            : ((3*x + 7*y) % 103 < 38 ? 0xffe65027u : 0xff2cb8aeu);
    }
    return result;
}

void exercise(dock::ControlGlass& glass, int w, int h, RECT lens) {
    const int width=lens.right-lens.left, height=lens.bottom-lens.top;
    const auto span=std::min(width,height);
    const int cx=lens.left+width/2, cy=lens.top+height/2;
    const auto a=pattern(w,h,false), b=pattern(w,h,true);
    luma::Settings style;
    auto render=[&](const Image& source,float press=0,float side=0){
        Image out;
        require(glass.render(source,w,h,lens,.29f*span,style,press,
                              .28f*width*side,.28f*height*side,out),"glass draw failed");
        require(out.size()==source.size(),"wrong readback dimensions");
        return out;
    };
    auto rest=render(a);
    require(rest==render(a),"static output changed");
    auto pressed=render(a,1,1), swapped=render(b,1,1);
    require(rest==render(a,0,1),"release or restoring the original pattern failed");
    style.refraction=false;
    auto straight=render(a);
    style.view=2; // R/G = signed XY offset + .5, B = magnitude, normalized by span.
    auto zero=render(a,1,1);
    style.refraction=true;
    auto left=render(a,1,-1), right=render(a,1,1), other=render(b,1,1);
    const auto centre=size_t(cy)*w+cx;
    const int shift=width>=height?16:8;
    require(((left[centre]>>shift)&255)>128 && ((right[centre]>>shift)&255)<127,
            "opposite off-centre presses did not reverse the centre displacement");
    int exterior=0,core=0,bent=0,pressure=0,changed=0;
    for (int y=0;y<h;++y) for(int x=0;x<w;++x) {
        const auto i=size_t(y)*w+x;
        require((rest[i]>>24)==255 && (pressed[i]>>24)==255,"lost opacity");
        // Exclude the physical shadow and the small change in aperture on press.
        if (x<lens.left-span/2 || x>=lens.right+span/2 ||
            y<lens.top-span/2 || y>=lens.bottom+span/2) {
            require(rest[i]==a[i] && pressed[i]==a[i] && swapped[i]==b[i],
                    "exterior pattern drifted");
            ++exterior;
        }
        if (std::abs(x-cx)>=width/4 || std::abs(y-cy)>=height/4) continue;
        ++core;
        require((zero[i]&255)==0,"non-zero direct offset with refraction disabled");
        require(right[i]==other[i],"background altered the optical path");
        bent+=rest[i]!=straight[i];
        pressure+=pressed[i]!=rest[i];
        changed+=swapped[i]!=pressed[i];
    }
    require(exterior>0 && core>0,"fixture lacks coverage");
    require(bent>core/4 && pressure>core/4 && changed>core/2,"inactive glass centre");
    std::cout<<w<<"x"<<h<<" exterior="<<exterior<<" core="<<core
             <<" refracted="<<bent<<" pressed="<<pressure<<" switched="<<changed<<'\n';
}
}

int main() try {
    luma::Settings settings;
    const auto source=pattern(64,48,false);
    const RECT lens{10,12,54,36};
    Image out;
    dock::ControlGlass missing(nullptr);
    require(!missing.render(source,64,48,lens,8,settings,0,0,0,out),"null device should fall back");
    luma::Renderer warp(nullptr,true);
    dock::ControlGlass glass(&warp);
    require(!glass.render(source,63,48,lens,8,settings,0,0,0,out),"accepted mismatched source");
    require(!glass.render(source,64,48,{},8,settings,0,0,0,out),"accepted empty aperture");
    exercise(glass,333,161,{49,41,273,111});
    exercise(glass,157,245,{42,57,117,197});
    return 0;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}

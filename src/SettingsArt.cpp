#include "SettingsArt.h"
#include <algorithm>
#include <cmath>

namespace dock {
namespace {
struct Color {float r,g,b;};
constexpr Color rgb(unsigned c){
    return {float(c>>16),float((c>>8)&255),float(c&255)};
}
Color mix(Color a,Color b,float t){
    return {a.r+(b.r-a.r)*t,a.g+(b.g-a.g)*t,a.b+(b.b-a.b)*t};
}
float smooth(float a,float b,float x){
    const float t=std::clamp((x-a)/(b-a),0.f,1.f);
    return t*t*(3-2*t);
}
float sq(float x){return x*x;}
float glow(float x){return 1/(1+x*x);}
unsigned pixel(Color c,float noise){
    auto channel=[&](float v){return unsigned(std::clamp(v+noise,0.f,255.f));};
    return 0xff000000u|(channel(c.r)<<16)|(channel(c.g)<<8)|channel(c.b);
}
}

std::vector<std::uint32_t> settingsArt(int w,int h,bool dark){
    if(w<1||h<1)return {};
    std::vector<std::uint32_t> art(size_t(w)*h);
    auto tone=[&](unsigned day,unsigned night){return rgb(dark?night:day);};
    // Calculate the two vertical profiles once per column. The foreground
    // folds use horizontal profiles to keep their steep sides smooth.
    struct Column {float sky,hill;};
    std::vector<Column> profile(w);
    for(int col=0;col<w;++col){
        float x=(col+.5f)/w;
        profile[col]={.29f-.32f*x+.14f*std::sin(10*x-.92f),
                      .35f+.33f*x-.245f*std::sin(8.32f*x+.52f)};
    }
    const float aa=1.f/h;
    unsigned seed=2191;
    for(int row=0;row<h;++row){
        const float y=(row+.5f)/h;
        const float spine=.673f-.126f*y-.42f*sq(y)+.022f*std::sin(5*y);
        const float curl=.569f+.88f*sq(y-.65f)+.016f*y;
        const float swell=.685f+.335f*sq(y-.98f)+.059f*std::sin(4.4f*y+.8f);
        for(int col=0;col<w;++col){
            const float x=(col+.5f)/w;
            const float a=y-profile[col].hill,b=x-spine,c=x-curl,d=x-swell;
            const bool behindReef=d<aa*.5f;
            const bool behindTurn=behindReef && c<aa*.5f;
            Color color{};
            // Skip the portions hidden by a nearer fold. Only the narrow
            // antialiased transition needs the two adjacent surfaces.
            if(behindTurn && b<aa*.4f){
                if(a<aa){
                    const float sky=y-profile[col].sky;
                    color=mix(tone(0x5d9dff,0x0b4985),tone(0xc1beff,0x5c49a4),smooth(0,.54f,x-.3f*y));
                    color=mix(color,tone(0x92f6fc,0x44d9e9),.72f*glow((sky+.05f)*8));
                    auto mist=mix(tone(0x83f6f0,0x119ac1),tone(0xffb8c2,0xb35195),smooth(.21f,.74f,x+.14f*y));
                    mist=mix(mist,tone(0xffeed1,0xff9197),.83f*glow((x-.50f)*10+(y-.19f)*5));
                    color=mix(color,mist,smooth(-.015f,.008f,sky));
                    color=mix(color,tone(0x168ae7,0x083a99),.4f*glow((a+.05f)*6));
                }
                if(a>-aa){
                    auto left=mix(tone(0x11ebd8,0x06babb),tone(0x0457ea,0x0a2d91),smooth(-.12f,.52f,a+.42f*x));
                    left=mix(left,tone(0x14166e,0x050c37),smooth(.14f,.84f,a+.87f*x));
                    left=mix(left,tone(0x2dedff,0x1596dd),.47f*glow((a-.38f+1.1f*x)*13));
                    left=mix(left,tone(0xcdfffa,0x81f4ff),.92f*glow(a*(27.f+125*x)));
                    left=mix(left,tone(0x326afe,0x1737b0),.78f*glow((a-1.05f+1.35f*x)*5));
                    color=mix(color,left,smooth(-aa,aa,a));
                }
                color=mix(color,tone(0x241fbf,0x110f71),.50f*glow(b*17));
            }
            if(behindTurn && b>-aa*.4f){
                const auto edge=mix(tone(0xffefe1,0xffb2cb),tone(0x9bffff,0x42e7f3),smooth(.24f,.96f,y));
                auto fold=mix(tone(0xfd7ab4,0xc0308f),tone(0x0876fa,0x0d42d7),smooth(0,.8f,y));
                fold=mix(fold,tone(0x29198c,0x080644),smooth(.02f,.16f,b-.06f*y));
                fold=mix(fold,edge,.96f*glow(b*(72-45*y)));
                fold=mix(fold,tone(0xc1c1ff,0x627ff6),.47f*glow((b-.124f*sq(y))*66));
                fold=mix(fold,tone(0xe7fbff,0xa2cfff),.67f*glow((b-.014f+.014f*y)*170));
                color=mix(color,fold,smooth(-aa*.4f,aa*.4f,b));
            }
            if(behindTurn)color=mix(color,tone(0x232255,0x060427),.54f*glow((c+.008f)*22));
            if(behindReef && c>-aa*.5f){
                auto turn=mix(tone(0xffbf92,0xfc8377),tone(0xcf60b2,0xb0469b),smooth(.04f,.22f,c+.09f*y));
                turn=mix(turn,tone(0x5228ae,0x260e7c),smooth(.08f,.32f,c+.10f*y));
                turn=mix(turn,tone(0x1376fc,0x1449cf),smooth(.36f,1.f,y));
                turn=mix(turn,tone(0xfff0cf,0xffc9bc),.95f*glow(c*(34+34*y)));
                turn=mix(turn,tone(0xffc0ec,0xffa7ec),.47f*glow((c-.105f+.142f*y)*52));
                color=mix(color,turn,smooth(-aa*.5f,aa*.5f,c));
            }
            if(behindReef)color=mix(color,tone(0x271361,0x05042e),.43f*glow(d*19));
            if(d>-aa*.5f){
                auto reef=mix(tone(0x6453ff,0x3c31cf),tone(0x21117b,0x100c52),smooth(.01f,.21f,d));
                reef=mix(reef,tone(0x169ae5,0x0745a4),smooth(.18f,.34f,d+.10f-.18f*y));
                reef=mix(reef,tone(0xb5eaff,0x62befe),.86f*glow(d*(21+43*y)));
                reef=mix(reef,tone(0xad9fff,0x776aef),.7f*glow((d-.092f+.09f*y)*90));
                color=mix(color,reef,smooth(-aa*.5f,aa*.5f,d));
            }
            // A deterministic fraction of a code value softens 8-bit banding.
            seed=seed*1664525u+1013904223u;
            art[size_t(row)*w+col]=pixel(color,float(seed>>16)/65536);
        }
    }
    return art;
}
}

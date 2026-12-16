#include "WidgetArt.h"
#include "TaskLayout.h"
#include "TaskTint.h"
#include "Personal.h"
#include "Renderer.h"
#include <d2d1_1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <string_view>
#include <tuple>

namespace widgets {
namespace personal {
struct Texture {
    // The card and the live settings preview share decoded pixels, but
    // each swap chain creates its own Direct2D resource domain.
    struct Entry {
        Microsoft::WRL::ComPtr<ID2D1Device> device;
        Microsoft::WRL::ComPtr<ID2D1BitmapBrush> brush;
    };
    Entry latest,other;
};
}
namespace {
using Microsoft::WRL::ComPtr;
using luma::check;
using D2D1::ColorF;
using D2D1::Point2F;
using D2D1::RectF;
using D2D1::RoundedRect;
using Point = D2D1_POINT_2F;
using Box = D2D1_RECT_F;

constexpr Box monthLabel{8,6,98,37}, prevButton{98,6,128,37}, nextButton{128,6,160,37};
bool inside(Box b,float x,float y){
    return x>=b.left && x<b.right && y>=b.top && y<b.bottom;
}

ColorF systemInk(int index){
    auto c=GetSysColor(index);
    return ColorF(GetRValue(c)/255.f,GetGValue(c)/255.f,GetBValue(c)/255.f);
}
ColorF alpha(ColorF c,float a){c.a*=a; return c;}

enum class Font { Numeral, Time, Chinese, Title, Item, City };
struct Resources {
    ComPtr<ID2D1Factory1> factory;
    ComPtr<IDWriteFactory> write;
    std::array<ComPtr<ID2D1PathGeometry>,3> weatherPaths;
    std::array<ComPtr<ID2D1RoundedRectangleGeometry>,2> stackMasks;
    using Style = std::tuple<Font,float,bool>;
    std::map<Style,ComPtr<IDWriteTextFormat>> formats;
    // Only static labels and short numeric runs are cached. User content never
    // outlives the frame, and layout objects hold no references to D3D devices.
    using Key = std::tuple<Style,std::wstring,float>;
    std::map<Key,ComPtr<IDWriteTextLayout>> labels;

    Resources(){
        check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,factory.GetAddressOf()));
        check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
              reinterpret_cast<IUnknown**>(write.GetAddressOf())));
    }

    IDWriteTextFormat* format(Style s){
        if(auto it=formats.find(s);it!=formats.end()) return it->second.Get();
        auto [face,size,left]=s;
        const bool numerals=face==Font::Numeral || face==Font::Time;
        auto weight=face==Font::Title || face==Font::City ? DWRITE_FONT_WEIGHT_SEMI_BOLD :
                    face==Font::Time ? DWRITE_FONT_WEIGHT_MEDIUM :
                    DWRITE_FONT_WEIGHT_NORMAL;
        ComPtr<IDWriteTextFormat> fmt;
        check(write->CreateTextFormat(numerals ? L"Segoe UI" : L"Microsoft YaHei UI",
              nullptr,weight,DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,
              size,L"zh-CN",&fmt));
        check(fmt->SetTextAlignment(left ? DWRITE_TEXT_ALIGNMENT_LEADING : DWRITE_TEXT_ALIGNMENT_CENTER));
        check(fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER));
        check(fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
        if(face==Font::Item || face==Font::City){
            ComPtr<IDWriteInlineObject> ellipsis;
            check(write->CreateEllipsisTrimmingSign(fmt.Get(),&ellipsis));
            DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER,0,0};
            check(fmt->SetTrimming(&trim,ellipsis.Get()));
        }
        return formats.emplace(s,std::move(fmt)).first->second.Get();
    }

    ComPtr<IDWriteTextLayout> layout(Style style,std::wstring_view text,float width){
        const bool cache=std::get<0>(style)!=Font::Item && std::get<0>(style)!=Font::City;
        Key key;
        if(cache){
            key={style,std::wstring(text),width};
            if(auto it=labels.find(key);it!=labels.end()) return it->second;
        }
        ComPtr<IDWriteTextLayout> out;
        check(write->CreateTextLayout(text.data(),UINT32(text.size()),format(style),
                                      width,80.f,&out));
        if(cache){
            if(labels.size()>=192) labels.clear();
            labels.emplace(std::move(key),out);
        }
        return out;
    }
};

struct Art {
    Resources& resources;
    ID2D1DeviceContext* dc;
    const View& v;
    ComPtr<ID2D1SolidColorBrush> solid;
    ColorF ink,subtle,opposite,blue,red,orange;

    Art(Resources& res,ID2D1DeviceContext* ctx,const View& view)
        : resources(res),dc(ctx),v(view),
          ink(v.contrast ? systemInk(COLOR_WINDOWTEXT) : ColorF(v.light ? 0x0e1420 : 0xffffff)),
          subtle(alpha(ink,v.contrast ? 1.f : .80f)),
          opposite(v.contrast ? systemInk(COLOR_WINDOW) : ColorF(v.light ? 0xffffff : 0x060b14)),
          blue(v.contrast ? ink : ColorF(v.light ? 0x0054b4 : 0x8bd5ff)),
          red(v.contrast ? ink : ColorF(v.light ? 0xc31524 : 0xff8177)),
          orange(v.contrast ? ink : ColorF(v.light ? 0xd85400 : 0xffa33e)){
        if(v.contrast){
            // High contrast disables the wallpaper in both hosts. Keep the
            // brighter system color on the shared dark fallback surface.
            auto brightness=[](ColorF c){return .2126f*c.r+.7152f*c.g+.0722f*c.b;};
            if(brightness(ink)<brightness(opposite))std::swap(ink,opposite);
            subtle=blue=red=orange=ink;
        }
        check(dc->CreateSolidColorBrush(ink,&solid));
    }
    auto* brush(ColorF c){solid->SetColor(c); return solid.Get();}
    void disk(Point p,float r,ColorF c){
        dc->FillEllipse(D2D1::Ellipse(p,r,r),brush(c));
    }
    void ring(Point p,float r,float width,ColorF c){
        if(!v.contrast) dc->DrawEllipse(D2D1::Ellipse(p,r,r),brush(alpha(opposite,.32f)),width+1.4f);
        dc->DrawEllipse(D2D1::Ellipse(p,r,r),brush(c),width);
    }
    void stroke(Point p,Point q,float width,ColorF c){
        dc->DrawLine(p,q,brush(c),width);
        disk(p,width*.5f,c);
        disk(q,width*.5f,c);
    }
    void label(std::wstring_view text,Font face,float size,float x,float y,float w,
               ColorF col,bool left=false,bool solidBacking=false){
        if(text.empty() || col.a<=0) return;
        auto glyphs=resources.layout({face,size,left},text,w);
        Point origin=Point2F(left ? x : x-w*.5f,y-40.f);
        drawText(glyphs.Get(),origin,size,col,solidBacking);
    }
    void drawText(IDWriteTextLayout* glyphs,Point origin,float size,ColorF col,bool solidBacking=false){
        constexpr auto flags=D2D1_DRAW_TEXT_OPTIONS_NO_SNAP;
        if(!v.contrast && !solidBacking){
            // The glass shader protects local contrast. A single soft offset
            // preserves the counters of small CJK glyphs at fractional DPI.
            const bool finePrint=size<15.f;
            const float shade=v.light?.14f:finePrint?.32f:.24f;
            dc->DrawTextLayout(Point2F(origin.x,origin.y+(finePrint?.62f:.84f)),glyphs,
                               brush(alpha(opposite,shade*col.a)),flags);
        }
        dc->DrawTextLayout(origin,glyphs,brush(col),flags);
    }
    void focus(int id,Box b,float radius=7){
        if(v.focus!=id) return;
        auto r=RoundedRect(b,radius,radius);
        dc->DrawRoundedRectangle(r,brush(opposite),3.f);
        dc->DrawRoundedRectangle(r,brush(ink),1.5f);
    }
    void highlight(int id,Box b){
        if(v.hovered==id || v.pressed==id){
            dc->FillRoundedRectangle(RoundedRect(b,8,8),
                brush(alpha(ink,v.pressed==id ? .17f : .09f)));
        }
        focus(id,b);
    }
    void clock(bool digital);
    void countdown();
    void countdownFace(bool picker);
    void calendar(const State& state);
    void tasks(const State& state);
    void weather();
    void music();
    void gauge(Point center,float radius,float width,float percent,ColorF tint);
    void systemStatus();
    void battery();
    void note();
    void photos();
    void shelf();
    void contents(const State& state);
    void pageDots(const StackVisual& stack,float width,float visibility);
};

std::wstring pairDigits(unsigned n){
    return (n<10 ? L"0" : L"")+std::to_wstring(n);
}

// Fade transformed content as a unit only during a transition. A settled
// card draws straight to the swap chain without any intermediate layers.
template<class Draw>
void detailLayer(Art& art,float amount,Point anchor,float scale,float dy,Draw draw){
    if(amount<=0)return;
    if(amount>=1&&scale==1&&dy==0){draw();return;}
    auto* dc=art.dc;
    D2D1::Matrix3x2F base;
    dc->GetTransform(&base);
    const D2D1_LAYER_PARAMETERS1 layer{D2D1::InfiniteRect(),nullptr,D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
        D2D1::Matrix3x2F::Identity(),amount,nullptr,D2D1_LAYER_OPTIONS1_NONE};
    if(amount<1)dc->PushLayer(&layer,nullptr);
    dc->SetTransform(D2D1::Matrix3x2F::Scale(scale,scale,anchor)*D2D1::Matrix3x2F::Translation(0,dy)*base);
    auto restore=[&]{dc->SetTransform(base);if(amount<1)dc->PopLayer();};
    try{draw();}catch(...){restore();throw;}
    restore();
}

#include "WeatherArt.inl"
#include "MusicArt.inl"
#include "TelemetryArt.inl"
#include "CountdownArt.inl"

void Art::clock(bool digital){
    const auto& now=v.now;
    if(digital){
        const wchar_t* days[]={L"星期日",L"星期一",L"星期二",L"星期三",L"星期四",L"星期五",L"星期六"};
        label(pairDigits(now.wHour)+L":"+pairDigits(now.wMinute),Font::Time,47,84,71,157,ink);
        auto date=std::to_wstring(now.wMonth)+L"月"+std::to_wstring(now.wDay)+L"日";
        label(date+L"  "+days[now.wDayOfWeek%7],Font::Chinese,14,84,113,150,ink);
    } else {
        const Point center=Point2F(84,84);
        auto radial=[](float minute,float r){
            float a=minute*.10471975512f;
            return Point2F(84+r*std::sin(a),84-r*std::cos(a));
        };
        for(int n=0;n<60;++n){
            bool major=n%5==0;
            auto a=radial(float(n),major ? 67.f : 70.2f),b=radial(float(n),74.f);
            const float weight=major ? 1.8f : 1.12f;
            if(!v.contrast) dc->DrawLine(a,b,brush(alpha(opposite,major ? .36f : .26f)),weight+1.35f);
            dc->DrawLine(a,b,brush(major ? ink : subtle),weight);
            if(major){
                auto pos=radial(float(n),54.f);
                label(std::to_wstring(n ? n/5 : 12),Font::Numeral,17.5f,pos.x,pos.y-.7f,29,ink);
            }
        }
        // Fine counterweight and a subtly wider hour hand. Keyline keeps both
        // hands distinguishable as they sweep across a bright numeral.
        auto hand=[&](float minute,float len,float width){
            auto tip=radial(minute,len);
            stroke(center,tip,width+1.55f,alpha(opposite,.49f));
            stroke(center,tip,width,ink);
        };
        float minutes=now.wMinute+now.wSecond/60.f;
        hand((now.wHour%12)*5.f+minutes/12.f,33.f,5.2f);
        hand(minutes,42.f,3.65f);
        disk(center,4.55f,ink);
        float second=float(now.wSecond);
        auto tail=radial(second,-14.f),tip=radial(second,68.5f);
        if(!v.contrast) stroke(tail,tip,2.9f,alpha(opposite,.38f));
        stroke(tail,tip,1.6f,orange);
        disk(center,3.1f,orange);
        disk(center,1.22f,opposite);
    }
    focus(ToggleClock,RectF(6,6,162,162),23);
}

#include "CalendarArt.inl"

#include "TaskArt.inl"
#include "PersonalArt.inl"

void Art::contents(const State& state){
    switch(v.kind){
    case Kind::Clock:    if(v.countdown)countdown();else clock(v.digital); break;
    case Kind::Calendar: calendar(state); break;
    case Kind::Tasks:    tasks(state); break;
    case Kind::Weather:  weather(); break;
    case Kind::Music:    music(); break;
    case Kind::System:   systemStatus(); break;
    case Kind::Battery:  battery(); break;
    case Kind::Note:     note(); break;
    case Kind::Photos:   photos(); break;
    case Kind::Shelf:    shelf(); break;
    }
}

void Art::pageDots(const StackVisual& stack,float width,float visibility){
    if(stack.count<2||visibility<=0)return;
    // Keep the margin clear of the analogue dial and the calendar's last
    // column. Smaller end dots indicate more cities beyond this window.
    const int shown=std::min(stack.count,7);
    const int first=std::clamp(stack.page-shown/2,0,stack.count-shown);
    for(int i=0;i<shown;++i){
        const bool selected=first+i==stack.page;
        const bool more=(i==0&&first>0)||(i==shown-1&&first+shown<stack.count);
        const Point p{width-6.f,side*.5f+(i-(shown-1)*.5f)*8.f};
        const float r=selected?2.1f:more?1.05f:1.55f;
        if(selected&&stack.previous&&!v.contrast){
            const float travel=std::clamp(stack.previous->position(),-1.f,1.f);
            const float y=p.y-std::clamp(travel*8.f,-8.f*(shown-i-1),8.f*i);
            stroke({p.x,y},{p.x,p.y},3.25f,alpha(ink,visibility*.64f));
        }
        disk(p,r+.65f,alpha(opposite,(v.contrast?1.f:.35f)*visibility));
        if(v.contrast&&!selected)
            dc->DrawEllipse(D2D1::Ellipse(p,r,r),brush(alpha(ink,visibility)),1.f);
        else disk(p,r,alpha(ink,(selected?1.f:.56f)*visibility));
    }
}

} // namespace

int hit(const State& state,const View& v,float x,float y){
    if(personalKind(v.kind))return personalHit(v,x,y);
    if(x<0 || y<0 || y>=side || x>=(v.wideCard ? wide : side)) return None;
    if(v.kind==Kind::Music) return musicHit(v,x,y);
    if(v.kind==Kind::Weather) return v.weather.valid?WeatherDetail:None;
    if(v.kind==Kind::System||v.kind==Kind::Battery) return None;
    if(v.kind==Kind::Clock) return v.countdown?timerHit(v,x,y):ToggleClock;
    if(v.kind==Kind::Calendar){
        if(inside(monthLabel,x,y)) return Today;
        if(inside(prevButton,x,y)) return Previous;
        if(inside(nextButton,x,y)) return Next;
        return CalendarGrid(v).markerAt(state,x,y);
    }
    const TaskLayout layout(v.wideCard);
    if(v.entry.active){
        if(inside(layout.cancel(),x,y))return TaskCancel;
        if(inside(layout.add(),x,y))return TaskSave;
        return None;
    }
    if(inside(layout.add(),x,y) || (state.tasks.empty() && inside(layout.empty(),x,y))) return Add;
    const int count=int(state.tasks.size());
    const int start=std::clamp(v.firstTask,0,std::max(0,count-layout.rows));
    for(int row=0;row<layout.rows && start+row<count;++row)
        if(inside(layout.row(row,count),x,y))
            return (x<layout.textLeft?0:EditTaskBase)+start+row;
    return None;
}

void paint(luma::Renderer& renderer,const State& state,const View& view,
           float scale,float cx,float cy,const StackVisual& stack){
    thread_local Resources resources;
    auto* dc=renderer.foreground(resources.factory.Get());
    Art art(resources,dc,view);
    D2D1_MATRIX_3X2_F previous;
    dc->GetTransform(&previous);
    const float w=view.wideCard ? float(wide) : float(side);
    const D2D1::Matrix3x2F base(scale,0,0,scale,cx-w*.5f*scale,cy-side*.5f*scale);
    dc->BeginDraw();
    dc->SetTransform(base);
    try {
        if(!stack.previous)art.contents(state);
        else{
            // Push the fixed mask before moving the content. The underlying
            // refracted glass, pager and edit controls never ride the slide.
            const auto bounds=RectF(3,3,w-3,side-3);
            auto& mask=resources.stackMasks[view.wideCard?1:0];
            if(!mask)check(resources.factory->CreateRoundedRectangleGeometry(
                RoundedRect(bounds,24,24),&mask));
            auto layer=[&](Art& page,float offset,float zoom,float opacity){
                if(opacity<=0)return;
                const D2D1_LAYER_PARAMETERS1 params{bounds,mask.Get(),D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                    D2D1::Matrix3x2F::Identity(),opacity,nullptr,D2D1_LAYER_OPTIONS1_NONE};
                dc->PushLayer(&params,nullptr);
                dc->SetTransform(D2D1::Matrix3x2F::Scale(zoom,zoom,Point2F(w*.5f,side*.5f))*
                                 D2D1::Matrix3x2F::Translation(0,offset)*base);
                try{page.contents(state);}
                catch(...){dc->PopLayer();throw;}
                dc->SetTransform(base);
                dc->PopLayer();
            };
            // Use the same depth curve in both directions. Reversing a
            // gesture swaps which view is live without a size/opacity jump.
            auto drawPage=[&](Art& page,float offset){
                const float depth=std::min(1.f,std::abs(offset));
                const float z=depth*depth*(3.f-2.f*depth);
                layer(page,side*offset*(1.f-.07f*z),1.f-.136f*z,1.f-z*.60f-depth*depth*.40f);
            };
            for(const auto& snapshot:stack.previous->leaving){
                Art outgoing(resources,dc,snapshot.view);
                drawPage(outgoing,snapshot.position(stack.progress));
            }
            drawPage(art,stack.previous->position());
        }
        art.pageDots(stack,w,std::clamp(stack.hover,0.f,1.f));
        if(view.editing){
            // Use the swap chain's transparent margin for edit controls.
            // Hold the buttons on their hit targets while the glass breathes.
            if(stack.editScale>0)dc->SetTransform(D2D1::Matrix3x2F(
                stack.editScale,0,0,stack.editScale,stack.editPad,stack.editPad));
            const ColorF face(view.contrast?art.opposite:ColorF(0xf7f8fc,.98f));
            const ColorF ink(view.contrast?art.ink:ColorF(0x1c2331));
            auto badge=[&](float x,float y,float span){
                auto r=RoundedRect(RectF(x-span,y-10,x+span,y+10),10,10);
                dc->FillRoundedRectangle(r,art.brush(face));
                dc->DrawRoundedRectangle(r,art.brush(alpha(ink,.20f)),.8f);
            };
            badge(6,6,10);
            art.stroke({2,6},{10,6},1.9f,ink);
            if(view.kind!=Kind::Clock&&view.kind!=Kind::Music){
                const float x=w-19, y=side-3;
                badge(x,y,21);
                art.label(view.wideCard?L"1×1":L"1×2",Font::Numeral,12,x,y,39,ink,false,true);
            }
        }
    } catch(...){
        dc->SetTransform(previous);
        dc->EndDraw();
        throw;
    }
    dc->SetTransform(previous);
    check(dc->EndDraw());
}
} // namespace widgets

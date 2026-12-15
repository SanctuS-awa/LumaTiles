#include "WidgetArt.h"
#include "Renderer.h"
#include <d2d1_1.h>
#include <dwrite.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <string_view>
#include <tuple>

namespace widgets {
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
constexpr Box addButton{299,5,343,44}, addEmpty{10,44,340,156};
constexpr int rows=4;
Box rowBounds(int n){
    float top=44.f+28.f*n;
    return RectF(10,top,340,top+28);
}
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
          subtle(alpha(ink,v.contrast ? 1.f : .85f)),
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
        constexpr auto flags=D2D1_DRAW_TEXT_OPTIONS_NO_SNAP;
        if(!v.contrast && !solidBacking){
            // Sub-DIP offsets follow just the cached glyphs. The small reverse
            // rim separates thin strokes from highlights and dark foliage
            // without changing the glass between characters.
            auto shade=[&](float dx,float dy,float opacity){
                dc->DrawTextLayout(Point2F(origin.x+dx,origin.y+dy),glyphs.Get(),
                                   brush(alpha(opposite,opacity*col.a)),flags);
            };
            const bool fine=v.kind==Kind::Weather && size<=15;
            const float radius=fine ? .75f : size<=15 ? .63f : .78f;
            shade(-radius,0,fine ? .34f : .17f);
            shade( radius,0,fine ? .34f : .17f);
            shade(0,-radius,fine ? .28f : .14f);
            shade(0,radius+.12f,fine ? .52f : v.light ? .19f : .32f);
        }
        dc->DrawTextLayout(origin,glyphs.Get(),brush(col),flags);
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
    void calendar();
    void tasks(const State& state);
    void weather();
};

std::wstring pairDigits(unsigned n){
    return (n<10 ? L"0" : L"")+std::to_wstring(n);
}

#include "WeatherArt.inl"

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

void Art::calendar(){
    using namespace std::chrono;
    const auto monthNow=year{v.now.wYear}/month{unsigned(v.now.wMonth)};
    if(!monthNow.ok()) return;
    const auto shown=monthNow+months{v.monthDelta};
    if(!shown.ok()) return;
    const int lead=int(weekday{sys_days{shown/1}}.iso_encoding())-1;
    const int lastDay=int(unsigned((shown/last).day()));
    const int weekCount=(lead+lastDay+6)/7;
    const wchar_t* monthsCN[]={L"一月",L"二月",L"三月",L"四月",L"五月",L"六月",
                              L"七月",L"八月",L"九月",L"十月",L"十一月",L"十二月"};
    const unsigned m=unsigned(shown.month());
    highlight(Today,monthLabel);
    label(monthsCN[m-1],Font::Title,15,16,21.5f,49,red,true);
    if(shown.year()!=monthNow.year()){
        label(std::to_wstring(int(shown.year())),Font::Numeral,11.5f,79,22,37,subtle);
    }

    auto arrow=[&](int id,Box area,float x,float direction){
        const bool hot=v.hovered==id || v.focus==id || v.pressed==id;
        float visibility=hot ? 1.f : std::clamp(v.hover,0.f,1.f);
        if(visibility<=0) return;
        Point mid=Point2F(x+2*direction,22);
        disk(Point2F(x,22),11,alpha(opposite,visibility*(v.pressed==id ? .40f : hot ? .29f : .13f)));
        auto col=alpha(ink,visibility);
        stroke(Point2F(x-2*direction,17.7f),mid,1.8f,col);
        stroke(mid,Point2F(x-2*direction,26.3f),1.8f,col);
        focus(id,area);
    };
    arrow(Previous,prevButton,113,-1);
    arrow(Next,nextButton,143,1);

    constexpr std::wstring_view days=L"一二三四五六日";
    auto column=[](int i){ return 84.f+(i-3)*20.3f; };
    for(int i=0;i<7;++i)
        label(days.substr(i,1),Font::Chinese,10.5f,column(i),43,20,subtle);

    // Use all the available height even in a six-week month. Weekday headings
    // and arrows stay anchored so paging never moves a target.
    const float step=weekCount==6 ? 16.65f : weekCount==5 ? 20.f : 24.f;
    const float start=103.f-(weekCount-1)*step*.5f;
    for(int d=1;d<=lastDay;++d){
        int index=lead+d-1;
        const int col=index%7;
        float x=column(col),y=start+(index/7)*step;
        ColorF dateInk=col>=5 ? subtle : ink;
        const bool today=shown==monthNow && d==v.now.wDay;
        if(today){
            disk(Point2F(x,y),weekCount==6 ? 8.45f : 9.55f,
                v.contrast ? ink : ColorF(0xdf2736));
            dateInk=v.contrast ? opposite : ColorF(ColorF::White);
        }
        label(std::to_wstring(d),Font::Numeral,weekCount==6 ? 12.f : 13.f,x,y-.4f,20,dateInk,false,today);
    }
}

void Art::tasks(const State& state){
    const int count=int(state.tasks.size());
    const int remaining=int(std::count_if(state.tasks.begin(),state.tasks.end(),
                                         [](const Task& t){return !t.done;}));
    label(L"提醒事项",Font::Title,17,17,24,77,ink,true);
    label(std::to_wstring(remaining),Font::Numeral,18,93,23.5f,65,blue,true);

    bool hot=v.hovered==Add || v.pressed==Add;
    Point plus=Point2F(321,25);
    float r=v.pressed==Add ? 10.f : hot ? 12.f : 11.f;
    disk(plus,r,v.contrast ? ink : alpha(blue,hot ? 1.f : .92f));
    ColorF mark=v.contrast ? opposite : ColorF(v.light ? 0xffffff : 0x143450);
    stroke(Point2F(plus.x-5,plus.y),Point2F(plus.x+5,plus.y),1.9f,mark);
    stroke(Point2F(plus.x,plus.y-5),Point2F(plus.x,plus.y+5),1.9f,mark);
    focus(Add,RectF(306,10,336,40),15);
    if(count==0){
        // One unobtrusive action while the list is empty.
        ring(Point2F(109,93),8.f,1.55f,hot ? blue : subtle);
        label(L"添加第一条待办",Font::Chinese,14,127,93,143,hot ? ink : subtle,true);
        return;
    }
    int first=std::clamp(v.firstTask,0,std::max(0,count-rows));
    for(int row=0;row<rows && first+row<count;++row){
        int id=first+row;
        const Task& task=state.tasks[id];
        Box b=rowBounds(row);
        float y=b.top+14;
        if(row>0) dc->DrawLine(Point2F(43,b.top),Point2F(331,b.top),
                               brush(alpha(ink,.16f)),.8f);
        highlight(id,b);
        bool over=v.hovered==id || v.pressed==id;
        Point bullet=Point2F(25,y);
        if(task.done){
            disk(bullet,8.f,blue);
            stroke(Point2F(21.4f,y+.1f),Point2F(24.f,y+2.7f),1.65f,mark);
            stroke(Point2F(24.f,y+2.7f),Point2F(28.6f,y-2.5f),1.65f,mark);
        } else {
            ring(bullet,v.pressed==id ? 6.8f : 7.65f,over ? 2.f : 1.55f,over ? blue : subtle);
            if(over) disk(bullet,4.65f,alpha(blue,.33f));
        }
        label(task.text,Font::Item,14,43,y,286,task.done ? subtle : ink,true);
    }
    if(count>rows && (v.hover>0 || v.focus>=0)){
        constexpr float track=101;
        const float h=std::max(12.f,track*float(rows)/count);
        const float y=49+(track-h)*first/(count-rows);
        dc->FillRoundedRectangle(RoundedRect(RectF(340,y,342.5f,y+h),1.25f,1.25f),
                                  brush(alpha(ink,.58f)));
    }
}
} // namespace

int hit(const State& state,const View& v,float x,float y){
    const bool large=v.kind==Kind::Tasks || v.kind==Kind::Weather;
    if(x<0 || y<0 || y>=side || x>=(large ? wide : side)) return None;
    if(v.kind==Kind::Weather) return WeatherCity;
    if(v.kind==Kind::Clock) return ToggleClock;
    if(v.kind==Kind::Calendar){
        if(inside(monthLabel,x,y)) return Today;
        if(inside(prevButton,x,y)) return Previous;
        if(inside(nextButton,x,y)) return Next;
        return None;
    }
    if(inside(addButton,x,y) || (state.tasks.empty() && inside(addEmpty,x,y))) return Add;
    const int count=int(state.tasks.size());
    const int start=std::clamp(v.firstTask,0,std::max(0,count-rows));
    for(int row=0;row<rows && start+row<count;++row)
        if(inside(rowBounds(row),x,y)) return start+row;
    return None;
}

void paint(luma::Renderer& renderer,const State& state,const View& view,
           float scale,float cx,float cy){
    thread_local Resources resources;
    auto* dc=renderer.foreground(resources.factory.Get());
    Art art(resources,dc,view);
    D2D1_MATRIX_3X2_F previous;
    dc->GetTransform(&previous);
    const float w=(view.kind==Kind::Tasks || view.kind==Kind::Weather) ? float(wide) : float(side);
    dc->BeginDraw();
    dc->SetTransform(D2D1::Matrix3x2F(scale,0,0,scale,cx-w*.5f*scale,cy-side*.5f*scale));
    try {
        switch(view.kind){
        case Kind::Clock:    art.clock(state.digital); break;
        case Kind::Calendar: art.calendar(); break;
        case Kind::Tasks:    art.tasks(state); break;
        case Kind::Weather:  art.weather(); break;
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

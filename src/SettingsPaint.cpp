#include "Dock.h"
#include "ControlGlass.h"
#include "SettingsArt.h"
#include "widgets/TaskTint.h"
#include <windowsx.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <stdexcept>

namespace dock {
namespace {
struct Buffer {
    HDC target,dc;
    HBITMAP bitmap;
    HGDIOBJ old;
    int width,height;
    Buffer(HDC output,RECT r):target(output),dc(CreateCompatibleDC(output)),
        bitmap(CreateCompatibleBitmap(output,r.right,r.bottom)),old(SelectObject(dc,bitmap)),
        width(r.right),height(r.bottom){ SetBkMode(dc,TRANSPARENT); }
    ~Buffer(){
        BitBlt(target,0,0,width,height,dc,0,0,SRCCOPY);
        SelectObject(dc,old);DeleteObject(bitmap);DeleteDC(dc);
    }
};
void fill(HDC dc,RECT box,COLORREF color){
    SetDCBrushColor(dc,color);
    FillRect(dc,&box,HBRUSH(GetStockObject(DC_BRUSH)));
}
// Two cubic segments per corner approximate the x³+y³=1 profile used by
// Surface.cpp. The first and last controls lie along the adjoining straight
// edges, so curvature starts and ends at zero. Small controls remain circular.
void continuousBox(Gdiplus::GraphicsPath& path,RECT r,int radius){
    using Gdiplus::PointF;
    const float left=float(r.left),top=float(r.top),right=float(r.right-1),bottom=float(r.bottom-1);
    const float reach=std::min({1.42f*radius,(right-left)*.5f,(bottom-top)*.5f});
    auto corner=[&](float x,float y,float dx,float dy){
        auto point=[&](float u,float v){
            return PointF(x+reach*(dx*u-dy*v),y+reach*(dy*u+dx*v));
        };
        constexpr float a=.273f,b=.793700526f; // diagonal coordinate = cbrt(1/2)
        const auto mid=point(b,1-b);
        path.AddBezier(point(0,0),point(a,0),point(2*b-1,0),mid);
        path.AddBezier(mid,point(1,2-2*b),point(1,1-a),point(1,1));
    };
    corner(right-reach,top,1,0);
    corner(right,bottom-reach,0,1);
    corner(left+reach,bottom,-1,0);
    corner(left,top+reach,0,-1);
    path.CloseFigure();
}
void roundBox(HDC dc,RECT r,int radius,COLORREF color,COLORREF outline=CLR_INVALID,
              std::vector<uint32_t>* pixels=nullptr,unsigned alpha=255){
    using namespace Gdiplus;
    const int x=r.left,y=r.top,w=r.right-r.left-1,h=r.bottom-r.top-1;
    const int d=std::min({radius*2,w,h});
    if(d<=0)return;
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    GraphicsPath path;
    if(d*4<=std::min(w,h)*3)continuousBox(path,r,radius);
    else{
        path.AddArc(x,y,d,d,180,90);
        path.AddArc(x+w-d,y,d,d,270,90);
        path.AddArc(x+w-d,y+h-d,d,d,0,90);
        path.AddArc(x,y+h-d,d,d,90,90);
        path.CloseFigure();
    }
    auto rgb=[](COLORREF c){return Color(GetRValue(c),GetGValue(c),GetBValue(c));};
    if(pixels){
        Bitmap img(w+1,h+1,(w+1)*4,PixelFormat32bppRGB,reinterpret_cast<BYTE*>(pixels->data()));
        TextureBrush texture(&img,WrapModeClamp);
        texture.TranslateTransform(float(x),float(y));
        g.FillPath(&texture,&path);
    }else{
        SolidBrush brush(Color(BYTE(alpha),GetRValue(color),GetGValue(color),GetBValue(color)));
        g.FillPath(&brush,&path);
    }
    if(outline!=CLR_INVALID){Pen pen(rgb(outline));g.DrawPath(&pen,&path);}
}
COLORREF mix(COLORREF a,COLORREF b,float t){
    auto lerp=[&](int x,int y){return BYTE(std::lround(std::lerp(float(x),float(y),t)));};
    return RGB(lerp(GetRValue(a),GetRValue(b)),lerp(GetGValue(a),GetGValue(b)),lerp(GetBValue(a),GetBValue(b)));
}
constexpr COLORREF swatches[]={RGB(0,122,255),RGB(165,77,226),RGB(247,63,135),RGB(244,68,62),
    RGB(251,137,12),RGB(245,187,7),RGB(42,176,88),RGB(124,127,133)};
void label(HDC dc,RECT box,HFONT font,COLORREF ink,const std::wstring& text,UINT align=DT_LEFT){
    auto old=SelectObject(dc,font);
    SetBkMode(dc,TRANSPARENT);
    SetTextColor(dc,ink);
    DrawTextW(dc,text.c_str(),-1,&box,align|DT_NOPREFIX|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS);
    SelectObject(dc,old);
}
}
SettingsWindow::SettingsWindow(App& owner):app(owner){}
SettingsWindow::~SettingsWindow()=default;

void SettingsWindow::resetGraphics(){
    rail={};preview={};knob={};railBase.clear();schemeArt.clear();
    if(ready)RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
}
void SettingsWindow::release(){
    resetGraphics();
    if(smallIcon.image)SendMessageW(hwnd,WM_SETICON,ICON_SMALL,0);
    smallIcon.image.reset();
    logo.image.reset();
    for(auto& f:{body,heading,smallFont,captionFont,glyph,titleFont,brand,digits,symbol})if(f)DeleteObject(f);
    body=heading=smallFont=captionFont=glyph=titleFont=brand=digits=symbol=nullptr;
    if(listBrush)DeleteObject(listBrush);
    listBrush=nullptr;
    if(editBrush)DeleteObject(editBrush);
    editBrush=nullptr;
    if(token)Gdiplus::GdiplusShutdown(token);
    token=0;
}

void SettingsWindow::appearance(){
    if(!token){
        Gdiplus::GdiplusStartupInput options;
        if(Gdiplus::GdiplusStartup(&token,&options,nullptr)!=Gdiplus::Ok)
            throw std::runtime_error("settings renderer");
    }
    // The sidebar follows the panel's own zoom; the shell follows monitor DPI.
    auto loadIcon=[&](ScaledIcon& slot,int pixels,bool windowIcon){
        if(slot.image&&slot.pixels==pixels)return;
        HICON icon{};
        if(FAILED(LoadIconWithScaleDown(app.instance,MAKEINTRESOURCEW(101),pixels,pixels,&icon)))return;
        if(windowIcon)SendMessageW(hwnd,WM_SETICON,ICON_SMALL,LPARAM(icon));
        slot.image.reset(icon);
        slot.pixels=pixels;
    };
    loadIcon(logo,px(41),false);
    loadIcon(smallIcon,GetSystemMetricsForDpi(SM_CXSMICON,GetDpiForWindow(hwnd)),true);
    DWORD light=1,count=sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&light,&count);
    if(app.config.theme)light=app.config.theme==1;
    HIGHCONTRASTW hc{sizeof(hc)};
    contrast=SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(hc),&hc,0)
        &&(hc.dwFlags&HCF_HIGHCONTRASTON);
    if(contrast){
        const auto paper=GetSysColor(COLOR_WINDOW),ink=GetSysColor(COLOR_WINDOWTEXT);
        colors={paper,paper,ink,ink,ink,paper,GetSysColor(COLOR_HIGHLIGHT),GetSysColor(COLOR_HIGHLIGHTTEXT),
                paper,paper,GetSysColor(COLOR_GRAYTEXT),ink};
    }else if(light){
        colors={RGB(248,248,250),RGB(255,255,255),RGB(29,29,31),RGB(98,98,106),
            RGB(229,229,234),RGB(233,233,237),RGB(0,103,221),RGB(255,255,255),
            RGB(211,230,255),RGB(223,224,229),RGB(146,147,155),RGB(202,42,40)};
    }else{
        colors={RGB(33,33,35),RGB(44,44,46),RGB(249,249,251),RGB(173,173,182),
            RGB(64,64,67),RGB(58,58,61),RGB(89,168,255),RGB(255,255,255),
            RGB(36,69,109),RGB(78,78,84),RGB(123,123,130),RGB(255,107,101)};
    }
    dark=!light&&!contrast;
    accent=contrast?colors.accent:swatches[app.config.accent];
    if(!contrast){
        const bool bright=app.config.accent==4||app.config.accent==5||app.config.accent==6;
        colors.accent=dark?mix(accent,RGB(255,255,255),.34f):mix(accent,0,bright?.36f:.14f);
        colors.onAccent=bright?RGB(32,30,25):RGB(255,255,255);
        colors.tint=mix(colors.card,accent,dark?.42f:.17f);
    }
    searchFill=contrast?colors.canvas:dark?RGB(37,38,41):RGB(224,226,231);
    if(editBrush)DeleteObject(editBrush);
    editBrush=CreateSolidBrush(searchFill);
    BOOL immersive=dark;
    resetGraphics();
    SetWindowTheme(list,contrast?nullptr:dark?L"DarkMode_Explorer":L"Explorer",nullptr);
    DwmSetWindowAttribute(hwnd,DWMWA_USE_IMMERSIVE_DARK_MODE,&immersive,sizeof(immersive));
    COLORREF borderColor=DWMWA_COLOR_NONE;
    DwmSetWindowAttribute(hwnd,DWMWA_BORDER_COLOR,&borderColor,sizeof(borderColor));
    DwmSetWindowAttribute(hwnd,DWMWA_CAPTION_COLOR,&colors.canvas,sizeof(COLORREF));
    if(listBrush)DeleteObject(listBrush);
    listBrush=CreateSolidBrush(colors.card);
    auto font=[&](HFONT& old,int size,int weight,LPCWSTR family=L"Microsoft YaHei UI"){
        HFONT prev=old;
        old=CreateFontW(-px(size),0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,family);
        if(prev)DeleteObject(prev);
    };
    font(body,13,FW_NORMAL);
    font(heading,14,FW_BOLD);
    font(titleFont,19,FW_BOLD);
    font(brand,16,FW_SEMIBOLD,L"Segoe UI");
    font(digits,31,FW_SEMIBOLD,L"Segoe UI Variable Display");
    font(smallFont,11,FW_NORMAL);
    font(captionFont,12,FW_NORMAL);
    font(glyph,15,FW_NORMAL,L"Segoe Fluent Icons");
    font(symbol,13,FW_NORMAL,L"Segoe Fluent Icons");
    for(auto& c:controls)SendMessageW(c.hwnd,WM_SETFONT,WPARAM(body),FALSE);
    SendMessageW(search,WM_SETFONT,WPARAM(body),FALSE);
    SendMessageW(list,WM_SETFONT,WPARAM(body),FALSE);
    SendMessageW(dateTitle,WM_SETFONT,WPARAM(body),FALSE);
    SendMessageW(dateList,WM_SETFONT,WPARAM(body),FALSE);
    SetWindowTheme(dateList,contrast?nullptr:dark?L"DarkMode_Explorer":L"Explorer",nullptr);
}

// Only the two local patterns below can enter the offscreen renderer. The
// clock, app icons and keyboard focus are composited after optical sampling.
void SettingsWindow::prepare(Layer& layer,RECT lens,int radius,float pressure,POINT contact){
    pressure=std::clamp(pressure,0.f,1.f);
    if(!pressure)contact={};
    if(layer.material==app.settings.glassPercent() && layer.pressure==pressure &&
       EqualRect(&layer.lens,&lens) && layer.touch.x==contact.x && layer.touch.y==contact.y)return;
    layer.lens=lens;layer.material=app.settings.glassPercent();layer.pressure=pressure;layer.touch=contact;
    layer.simplified=true;
    if(!app.opaque&&!contrast){
        ++settingsFrames;
        if(!layer.renderer)layer.renderer=std::make_unique<ControlGlass>(app.gpu.get());
        layer.simplified=!layer.renderer->render(layer.source,layer.w,layer.h,lens,float(radius),app.settings,
            pressure,float(contact.x),float(contact.y),layer.pixels);
    }
}

void SettingsWindow::drawRail(HDC dc,int left,int top){
    const auto& c=colors;
    const auto box=rect(railInset,railInset,214,height-2*railInset);
    if(rail.source.empty()){
        rail.w=box.right-box.left;rail.h=box.bottom-box.top;
        // A diffuse, low frequency version of the artwork. It stays in the
        // same coordinate system as the indicator while the latter travels.
        const auto swatch=settingsArt(32,16,dark);
        rail.source.resize(size_t(rail.w)*rail.h);
        for(int y=0;y<rail.h;++y)for(int x=0;x<rail.w;++x){
            float u=30.f*y/rail.h,v=14.f*x/rail.w;
            int i=int(v)*32+int(u);u-=int(u);v-=int(v);
            auto sample=[&](int shift,int base){
                auto value=[&](int index){return float((swatch[index]>>shift)&255);};
                float a=std::lerp(value(i),value(i+1),u);
                float b=std::lerp(value(i+32),value(i+33),u);
                return unsigned(std::lerp(float(base),std::lerp(a,b,v),dark?.075f:.05f))<<shift;
            };
            rail.source[size_t(y)*rail.w+x]=0xff000000u|sample(16,dark?42:246)|
                sample(8,dark?43:246)|sample(0,dark?47:249);
        }
        railBase=rail.source;
    }
    int y=px(navY+2)-box.top+int(std::lround(indicator.x*navH*dpi/96.f));
    RECT lens{px(9),y,rail.w-px(9),y+px(33)};
    bool filtering=GetWindowTextLengthW(search)>0;
    if(!filtering){
        if(!EqualRect(&rail.lens,&lens)&&!contrast){
            rail.source=railBase;
            // The colored selection belongs to the sidebar artwork below
            // the clear moving lens. Foreground icons are never sampled.
            int pad=px(1);
            float rad=(lens.bottom-lens.top)*.5f-pad;
            for(int row=lens.top;row<lens.bottom;++row){
                float v=row+.5f-(lens.top+lens.bottom)*.5f;
                float inset=rad-std::sqrt(std::max(0.f,rad*rad-v*v));
                for(int col=lens.left;col<lens.right;++col){
                    float coverage=std::clamp(std::min(float(std::min(col-lens.left,lens.right-1-col)-pad)-inset,
                        rad-std::abs(v))+.5f,0.f,1.f);
                    auto& pixel=rail.source[size_t(row)*rail.w+col];
                    COLORREF start=RGB((pixel>>16)&255,(pixel>>8)&255,pixel&255);
                    auto value=mix(start,accent,(dark?.28f:.19f)*coverage);
                    pixel=0xff000000u|GetRValue(value)<<16|GetGValue(value)<<8|GetBValue(value);
                }
            }
        }
        prepare(rail,lens,px(16),navForce.x,navTouch);
    }
    auto& image=filtering?railBase:rail.pixels;
    RECT frame=box;OffsetRect(&frame,-left,-top);
    if(rail.simplified||contrast||app.opaque){
        roundBox(dc,frame,px(railRadius),c.card,contrast?c.line:CLR_INVALID);
        OffsetRect(&lens,frame.left,frame.top);
        if(!filtering)roundBox(dc,lens,px(16),contrast?c.accent:c.tint);
    }else if(!left){
        roundBox(dc,frame,px(railRadius),0,CLR_INVALID,&image);
    }else{
        BITMAPINFO info{};
        auto& header=info.bmiHeader;
        header.biSize=sizeof(header);header.biWidth=rail.w;header.biHeight=-rail.h;
        header.biPlanes=1;header.biBitCount=32;
        SetDIBitsToDevice(dc,frame.left,frame.top,rail.w,rail.h,0,0,0,rail.h,image.data(),&info,DIB_RGB_COLORS);
    }
}

void SettingsWindow::drawPreview(HDC dc,RECT bounds,int id){
    const bool clock=id==ClockPreview;
    const int radiusPx=px(clock?itemRadius:groupRadius);
    auto& p=preview;
    const auto& c=colors;
    const int w=bounds.right,h=bounds.bottom;
    if(w!=p.w||h!=p.h){
        p.w=w;p.h=h;p.material=-1;
        p.source=settingsArt(w,h,dark);
    }
    const auto& cfg=app.config;
    if(!clock&&cfg.hidden){
        fill(dc,bounds,c.canvas);
        if(contrast)roundBox(dc,bounds,radiusPx,c.card,c.line);
        else{
            roundBox(dc,bounds,radiusPx,0,CLR_INVALID,&p.source);
            roundBox(dc,bounds,radiusPx,RGB(15,18,43),CLR_INVALID,nullptr,138);
        }
        COLORREF ink=contrast?c.ink:RGB(255,255,255);
        {
            using namespace Gdiplus;
            Graphics g(dc);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.TranslateTransform(w*.5f,float(px(71)));
            g.ScaleTransform(dpi/96.f,dpi/96.f);
            Pen stroke(Color(GetRValue(ink),GetGValue(ink),GetBValue(ink)),2.f);
            stroke.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
            g.DrawBezier(&stroke,-16,0,-14,-3,-12,-5,-10,-6);
            g.DrawBezier(&stroke,-5,-9,4,-12,12,-7,16,0);
            g.DrawBezier(&stroke,16,0,14,3,12,5,10,6);
            g.DrawBezier(&stroke,5,9,-4,12,-12,7,-16,0);
            g.DrawArc(&stroke,-5,-5,10,10,98.f,117.f);
            g.DrawArc(&stroke,-5,-5,10,10,278.f,117.f);
            g.DrawLine(&stroke,-13,-13,13,13);
        }
        label(dc,rect(0,89,contentW,30),heading,ink,L"程序坞已隐藏",DT_CENTER);
        return;
    }
    int count=std::min(app.count(),7);
    float scale=.74f*scaleOf(DockSize)/100.f;
    int pitch=int(std::lround(px(54)*scale));
    const int wide=clock?px(119):(count?pitch*count+px(24):px(186));
    const int high=clock?px(71):int(std::lround(px(68)*scale));
    int x=(w-wide)/2,y=(h-high)/2;
    if(!clock){
        x=px(18)+int(std::lround((w-wide-2*px(18))*(drag.active?drag.x:cfg.x)));
        y=px(18)+int(std::lround((h-high-2*px(18))*(drag.active?drag.y:cfg.y)));
    }
    RECT lens{x,y,x+wide,y+high};
    const int radius=clock?px(22):int(std::lround(px(20)*scale));
    prepare(p,lens,radius,force.x,touch);
    if(app.desk.test){
        const auto value=std::lround(p.pressure*100.f);
        if(value)SetPropW(child(id),L"GlassPressure",HANDLE(INT_PTR(value)));
        else RemovePropW(child(id),L"GlassPressure");
    }
    fill(dc,bounds,clock?c.card:c.canvas);
    if(contrast)roundBox(dc,bounds,radiusPx,c.canvas,c.line);
    else roundBox(dc,bounds,radiusPx,0,CLR_INVALID,p.simplified?&p.source:&p.pixels);
    if(p.simplified)roundBox(dc,lens,radius,c.card,c.line);
    auto ink=p.simplified?c.ink:RGB(255,255,255);
    auto centered=[&](RECT box,HFONT font,const wchar_t* text){
        if(!p.simplified){
            RECT shadow=box;OffsetRect(&shadow,0,px(1));
            label(dc,shadow,font,RGB(39,42,87),text,DT_CENTER);
        }
        label(dc,box,font,ink,text,DT_CENTER);
    };
    if(clock){
        SYSTEMTIME time{};GetLocalTime(&time);
        wchar_t large[16]{},date[48]{};
        swprintf_s(large,L"%02d:%02d",time.wHour,time.wMinute);
        swprintf_s(date,L"%d月%d日 星期%c",time.wMonth,time.wDay,L"日一二三四五六"[time.wDayOfWeek]);
        centered({x,y+px(4),x+wide,y+px(43)},digits,large);
        centered({x,y+px(42),x+wide,y+px(61)},smallFont,date);
    }else if(count){
        int d=int(std::lround(px(40)*scale));
        for(int i=0;i<count;++i){
            const auto item=app.artwork.find(cfg.paths[i]);
            int cx=x+px(12)+i*pitch+pitch/2;
            if(i==count-1&&app.count()>count){
                auto more=L"+"+std::to_wstring(app.count()-i);
                centered({cx-pitch/2,y,cx+pitch/2,y+high},heading,more.c_str());
                break;
            }
            if(item!=app.artwork.end() && item->second.image)
                DrawIconEx(dc,cx-d/2,y+(high-d)/2,item->second.image.get(),d,d,0,nullptr,DI_NORMAL);
            else centered({cx-d/2,y,cx+d/2,y+high},glyph,L"\uE8A9");
        }
    }else centered(lens,heading,L"＋  添加应用");
}

namespace {
void badge(HDC dc,RECT r,COLORREF fillColor,LPCWSTR icon,HFONT font,bool contrast){
    roundBox(dc,r,(r.bottom-r.top)*3/10,contrast?GetSysColor(COLOR_HIGHLIGHT):fillColor);
    label(dc,r,font,contrast?GetSysColor(COLOR_HIGHLIGHTTEXT):RGB(255,255,255),icon,DT_CENTER);
}
}

#include "SettingsComponentsPaint.inl"

void SettingsWindow::draw(HDC dc){
    RECT r{};GetClientRect(hwnd,&r);
    Buffer layer(dc,r);
    auto out=layer.dc;
    const auto& c=colors;
    const auto& cfg=app.config;
    const auto& s=app.desk.state;
    fill(out,r,c.canvas);
    auto text=[&](int x,int y,int w,int h,const std::wstring& value,HFONT f,COLORREF color){
        label(out,rect(x,y,w,h),f,color,value);
    };
    auto group=[&](int y,int h){
        roundBox(out,rect(contentX,y,contentW,h),px(groupRadius),c.card,contrast?c.line:mix(c.canvas,c.ink,dark?.1f:.07f));
    };
    auto divider=[&](int y,int inset=16){
        auto line=rect(contentX+inset,y,contentW-inset-16,1);
        line.bottom=line.top+1;
        fill(out,line,c.line);
    };
    auto row=[&](int mid,const wchar_t* name,const wchar_t* hint=nullptr,bool enabled=true){
        text(265,hint?mid-21:mid-12,260,24,name,body,enabled?c.ink:c.off);
        if(hint)text(265,mid,458,23,hint,captionFont,enabled?c.muted:c.off);
    };
    drawRail(out,0,0);
    roundBox(out,rect(22,54,188,31),px(15),searchFill,GetFocus()==search?accent:contrast?c.line:CLR_INVALID);
    text(32,54,18,31,L"\uE721",symbol,c.muted);
    if(!GetWindowTextLengthW(search)){
        const HICON mark=logo.image?logo.image.get():LoadIconW(app.instance,MAKEINTRESOURCEW(101));
        DrawIconEx(out,px(28),px(106),mark,px(41),px(41),0,nullptr,DI_NORMAL);
        text(79,103,129,24,L"LumaTiles",brand,c.ink);
        text(79,126,131,20,L"版本 0.1.4",captionFont,c.muted);
    }else{
        text(30,107,168,30,matches?L"搜索结果":L"没有匹配的设置",heading,c.ink);
        if(!matches)text(30,137,170,24,L"试试“壁纸”或“隐藏”",captionFont,c.muted);
    }
    for(int y:{160,512}){
        auto rule=rect(29,y,175,1);rule.bottom=rule.top+1;
        fill(out,rule,contrast?c.line:mix(searchFill,c.ink,.12f));
    }
    constexpr PCWSTR headings[]={L"外观",L"程序坞",L"固定应用",L"桌面小组件"};
    text(326,12,345,44,headings[page],titleFont,c.ink);
    auto scaleRow=[&](int mid,int id,const wchar_t* title){
        row(mid,title);
        label(out,rect(378,mid-13,74,26),body,c.muted,std::to_wstring(scaleOf(id))+L"%",DT_RIGHT);
    };
    if(page==Look){
        group(68,166);
        row(117,L"窗口外观");
        text(265,129,170,24,L"仅用于设置窗口",captionFont,c.muted);
        divider(179);
        row(206,L"强调色");
        text(250,240,400,30,L"液态玻璃",heading,c.ink);
        group(271,132);
        text(503,288,236,28,app.opaque?L"统一材质 · 简化显示":L"统一材质",body,c.ink);
        label(out,rect(690,288,98,28),body,c.muted,std::to_wstring(scaleOf(Material))+L"%",DT_RIGHT);
        text(503,358,76,25,L"清透",captionFont,c.muted);
        label(out,rect(607,358,82,25),captionFont,c.muted,L"均衡",DT_CENTER);
        label(out,rect(712,358,76,25),captionFont,c.muted,L"厚晶",DT_RIGHT);
        text(250,409,200,30,L"壁纸",heading,c.ink);
        group(440,121);
        constexpr PCWSTR tips[]={L"根据画面变化调整刷新频率",L"降低刷新频率，减少耗电",L"切换壁纸或手动刷新时更新"};
        row(472,L"动态壁纸",tips[cfg.wallpaperMode]);
        divider(505);
        row(532,app.sources.layer(app.monitor)?L"壁纸来源   ·   Wallpaper Engine":L"壁纸来源   ·   Windows");
    }else if(page==Dock){
        group(68,74);
        row(105,L"隐藏程序坞",cfg.hidden?L"关闭此开关或从通知区域恢复。桌面小组件仍可使用。":
            L"隐藏后，鼠标靠边或重启应用都不会显示程序坞。");
        if(!cfg.hidden)text(250,352,554,30,L"拖动预览中的程序坞可调整位置，按 Esc 取消。",captionFont,c.muted);
        group(398,108);
        scaleRow(425,DockSize,L"图标大小");
        divider(452);
        const bool anchored=(cfg.x==.5&&(cfg.y==0||cfg.y==1))||(cfg.y==.5&&(cfg.x==0||cfg.x==1));
        row(478,anchored?L"屏幕上的位置":L"屏幕上的位置   ·   自定");
        text(250,513,553,26,cfg.hidden?L"这里的调整将在恢复显示后生效。":
            L"也可以右键单击通知区域的 LumaTiles 图标，隐藏或显示程序坞。",captionFont,c.muted);
    }else if(page==Apps){
        text(250,72,235,30,L"已固定 "+std::to_wstring(app.count())+L" / "+std::to_wstring(MaxPins),body,c.muted);
        roundBox(out,rect(contentX,113,contentW,412),px(groupRadius),c.card,dropping?accent:c.line);
        int n=int(SendMessageW(list,LB_GETSELCOUNT,0,0));
        if(app.count())text(251,531,300,32,n?L"已选择 "+std::to_wstring(n)+L" 个应用":L"按住 Ctrl 或 Shift 可多选",captionFont,c.muted);
    }else if(detail>=0){
        drawDetails(out);
    }else if(libraryPane()){
        const auto hint=widgetPane==Catalog?L"关闭叠放后只显示当前卡片，可在下方切换。":
            L"保存当前桌面，随时切换小组件的摆放方式。";
        text(250,60,480,28,hint,captionFont,c.muted);
    }else if(widgetPane!=General){
        drawWidgetPane(out);
    }else{
        text(250,68,182,30,!app.desk.awake?L"小组件未能启动":
             editingDesktop?L"正在编辑桌面":s.desktopHidden?L"已暂时隐藏":L"在桌面上显示",heading,c.ink);
        group(103,228);
        for(const auto& item:widgetRows)if(item.index)divider(item.mid-(item.index==1?38:19),52);
        constexpr int detailX=388;
        text(300,183,190,30,L"提醒事项勾选色",captionFont,c.muted);
        if(s.stacked(5))text(476,259,252,30,L"低电量或接通电源时显示电池",captionFont,c.muted);
        text(411,297,81,30,app.desk.music.summary(app.desk),captionFont,c.muted);
        text(498,297,60,30,L"在线歌词",captionFont,c.muted);
        const int weatherIndex=weatherPage();
        const auto& weatherCard=app.desk.cards[weatherIndex];
        const auto& weather=weatherCard.view.weather;
        std::wstring status=weatherCard.city();
        if(!s.slot(weatherIndex).visible)status+=L" · 已暂停";
        else if(weather.loading)status+=L" · 查询中";
        else if(weather.valid)status+=L" · "+std::to_wstring(weather.temp)+L" °C";
        if(!weatherCard.city().empty())text(detailX,221,104,30,status,captionFont,c.muted);
        if(!weather.error.empty() && s.slot(weatherIndex).visible)
            text(251,332,536,26,weather.error,captionFont,c.danger);
        else if(!weatherCard.city().empty() && weatherCard.weather.deferRefresh && !weather.valid)
            text(251,332,536,26,L"天气将在手动刷新后更新",captionFont,c.muted);
        else text(251,332,550,26,editingDesktop?L"拖动卡片来排列，点左上角移除，点右下角调尺寸。":
            s.desktopHidden?L"恢复显示后会保留上面的选择。":L"点组件名称设置尺寸、叠放、材质与文字颜色。",captionFont,c.muted);
        text(250,355,200,30,L"样式与布局",heading,c.ink);
        group(395,184);
        scaleRow(418,widgets::Size,L"整体缩放");divider(442);
        row(465,L"文字颜色");divider(489);
        row(512,L"锁定位置");divider(534);
        row(556,L"登录 Windows 后自动启动");
    }
    if(dropping && page!=Apps){
        roundBox(out,rect(contentX,555,contentW,30),px(14),c.tint);
        label(out,rect(contentX,555,contentW,30),body,c.ink,L"松开即可固定应用",DT_CENTER);
    }
}

void SettingsWindow::drawScheme(HDC dc,RECT bounds,int id,bool selected,bool over){
    const auto& c=colors;
    fill(dc,bounds,c.card);
    RECT thumb=rect(6,5,96,63);
    if(selected||over){
        RECT ring=thumb;InflateRect(&ring,px(4),px(4));
        roundBox(dc,ring,px(itemRadius+4),selected?accent:c.off);
        InflateRect(&ring,-px(2),-px(2));roundBox(dc,ring,px(itemRadius+2),c.card);
    }
    const int w=thumb.right-thumb.left,h=thumb.bottom-thumb.top;
    if(schemeArt.empty())schemeArt=settingsArt(w,h,false);
    auto paint=[&](bool night){
        const COLORREF paper=night?RGB(41,42,47):RGB(255,255,255);
        const COLORREF pane=night?RGB(61,65,76):RGB(226,231,244);
        const COLORREF rule=night?RGB(102,106,117):RGB(203,208,217);
        roundBox(dc,thumb,px(itemRadius),0,CLR_INVALID,&schemeArt);
        if(night)roundBox(dc,thumb,px(itemRadius),RGB(23,13,37),CLR_INVALID,nullptr,99);
        roundBox(dc,rect(31,14,62,34),px(4),pane);
        roundBox(dc,rect(17,22,64,38),px(5),RGB(0,0,0),CLR_INVALID,nullptr,45);
        roundBox(dc,rect(17,20,64,38),px(5),paper);
        roundBox(dc,rect(17,20,21,38),px(4),pane);
        for(int i=0;i<3;++i)roundBox(dc,rect(20+i*5,24,3,3),px(2),
            i==0?RGB(255,95,87):i==1?RGB(254,188,46):RGB(40,200,65));
        roundBox(dc,rect(19,31,17,5),px(2),accent);
        for(int i=0;i<3;++i)roundBox(dc,rect(20,39+i*5,14,2),px(1),rule);
        roundBox(dc,rect(43,26,17,3),px(2),rule);
        roundBox(dc,rect(43,34,32,8),px(3),pane);
        roundBox(dc,rect(43,46,32,8),px(3),pane);
        roundBox(dc,rect(63,36,10,5),px(3),accent);
        roundBox(dc,rect(68,36,5,5),px(3),RGB(255,255,255));
    };
    paint(id==Theme+2);
    if(id==Theme){
        int save=SaveDC(dc);IntersectClipRect(dc,px(54),0,bounds.right,bounds.bottom);
        paint(true);RestoreDC(dc,save);
    }
    constexpr PCWSTR themes[]={L"自动",L"浅色",L"深色"};
    label(dc,rect(0,73,108,21),captionFont,selected?c.ink:c.muted,themes[id-Theme],DT_CENTER);
}

// Render the actual rail beneath the held thumb. No desktop frame, text
// or previous thumb is part of the sample.
void SettingsWindow::drawKnob(HDC dc,RECT bounds,RECT thumb,int progress,COLORREF track,
                              COLORREF empty,int lineHeight,int margin){
    const int w=bounds.right,h=bounds.bottom;
    if(knob.w!=w||knob.h!=h){
        knob.w=w;knob.h=h;knob.material=-1;knob.source.resize(size_t(w)*h);
    }
    const float cy=h*.5f,rad=lineHeight*.5f;
    for(int y=0;y<h;++y)for(int x=0;x<w;++x){
        float dx=std::max(0.f,std::abs(x+.5f-w*.5f)-(w*.5f-margin-rad));
        const float dy=y+.5f-cy;
        const auto c=mix(colors.card,x<progress?track:empty,std::clamp(rad+.5f-std::sqrt(dx*dx+dy*dy),0.f,1.f));
        knob.source[size_t(y)*w+x]=0xff000000u|GetRValue(c)<<16|GetGValue(c)<<8|GetBValue(c);
    }
    knob.material=-1;
    prepare(knob,thumb,(thumb.bottom-thumb.top)/2,.82f,{slide.grip,0});
    if(knob.simplified){roundBox(dc,thumb,px(12),colors.card,colors.ink);return;}
    BITMAPINFO info{};auto& b=info.bmiHeader;
    b.biSize=sizeof(b);b.biWidth=w;b.biHeight=-h;b.biPlanes=1;b.biBitCount=32;
    SetDIBitsToDevice(dc,0,0,w,h,0,0,0,h,knob.pixels.data(),&info,DIB_RGB_COLORS);
}

void SettingsWindow::drawSlider(HDC dc,RECT r,HWND w,bool over){
    const int low=int(SendMessageW(w,TBM_GETRANGEMIN,0,0)),high=int(SendMessageW(w,TBM_GETRANGEMAX,0,0));
    const int value=int(SendMessageW(w,TBM_GETPOS,0,0));
    const int pad=px(16),span=r.right-2*pad;
    const int x=pad+MulDiv(value-low,span,high-low),y=r.bottom/2;
    const int half=px(3),hw=px(over?14:13),hh=px(9);
    const auto& c=colors;
    const auto track=IsWindowEnabled(w)?accent:c.off;
    auto empty=contrast?c.ink:dark?RGB(82,82,87):RGB(218,219,223);
    fill(dc,r,c.card);
    RECT thumb{x-hw,y-hh,x+hw,y+hh};
    roundBox(dc,{pad-half,y-half,r.right-pad+half,y+half},half,empty);
    roundBox(dc,{pad-half,y-half,x+half,y+half},half,track);
    if(slide.hwnd==w&&!contrast&&!app.opaque){
        InflateRect(&thumb,px(1),px(2));
        drawKnob(dc,r,thumb,x,track,empty,2*half,pad-half);
        return;
    }
    RECT shadow=thumb;InflateRect(&shadow,px(1),px(1));OffsetRect(&shadow,0,px(1));
    roundBox(dc,shadow,px(11),0,CLR_INVALID,nullptr,dark?48:24);
    roundBox(dc,thumb,hh,contrast?c.canvas:RGB(255,255,255),contrast?c.ink:RGB(208,208,211));
}

void SettingsWindow::drawButton(HWND control,Style kind,HDC dc){
    const auto& c=colors;
    const int id=GetDlgCtrlID(control);
    const bool enabled=IsWindowEnabled(control)!=FALSE;
    bool over=enabled&&hovered==control;
    bool pressed=toggle.hwnd==control||(kind!=Style::Slider&&(SendMessageW(control,BM_GETSTATE,0,0)&BST_PUSHED)!=0);
    bool on=kind!=Style::Slider&&SendMessageW(control,BM_GETCHECK,0,0)==BST_CHECKED;
    RECT r{};GetClientRect(control,&r);
    Buffer buffer(dc,r);
    auto out=buffer.dc;
    wchar_t title[96]{};GetWindowTextW(control,title,96);
    auto box=r;
    const auto pos=std::find_if(controls.begin(),controls.end(),[&](const auto& b){return b.hwnd==control;});
    if(kind==Style::Disclosure){
        const auto& item=widgetRows[id-Component];
        fill(out,r,c.card);
        if(over||pressed)roundBox(out,box,px(9),c.ink,CLR_INVALID,nullptr,pressed?30:14);
        badge(out,rect(5,5,24,24),item.hue,item.icon,symbol,contrast);
        auto name=rect(41,0,pos->w-62,34);
        label(out,name,body,over?c.accent:c.ink,app.desk.displayTitle(item.index,item.title));
        label(out,rect(pos->w-22,0,20,34),symbol,over?c.accent:c.muted,L"\uE76C",DT_CENTER);
    }else if(kind==Style::Calendar)drawDateGrid(control,out);
    else if(kind==Style::Preview)drawPreview(out,r,id);
    else if(kind==Style::Scheme)drawScheme(out,r,id,on,over);
    else if(kind==Style::Slider)drawSlider(out,r,control,over);
    else if(kind==Style::Tint){
        fill(out,r,c.card);
        const int index=id-widgets::TaskTint;
        if(!index||contrast){
            InflateRect(&box,-px(2),-px(4));
            const auto bg=on?(contrast?c.accent:c.tint):over?c.hover:c.field;
            roundBox(out,box,px(11),bg,contrast?c.line:CLR_INVALID);
            const auto name=widgets::taskColors[index].name;
            label(out,box,captionFont,contrast&&on?c.onAccent:on?c.accent:c.ink,
                  index?std::wstring(1,*name):name,DT_CENTER);
        }else{
            auto rgb=widgets::taskTintRgb(index,!dark);
            auto color=RGB((rgb>>16)&255,(rgb>>8)&255,rgb&255);
            auto circle=[&](int radius,COLORREF paint){
                const int x=r.right/2,y=r.bottom/2,d=px(radius);
                roundBox(out,{x-d,y-d,x+d+1,y+d+1},d,paint);
            };
            if(on||over){
                circle(12,on?color:c.off);
                circle(10,c.card);
            }
            circle(pressed?7:8,color);
            if(on)label(out,r,symbol,dark?RGB(16,17,21):RGB(255,255,255),L"\uE73E",DT_CENTER);
        }
    }else if(kind==Style::Swatch){
        fill(out,r,c.card);
        auto color=swatches[id-Accent];
        if(on||over)roundBox(out,rect(2,2,28,28),px(14),on?color:c.off);
        roundBox(out,rect(4,4,24,24),px(12),c.card);
        box=rect(6,6,20,20);
        if(pressed)InflateRect(&box,-px(1),-px(1));
        roundBox(out,box,px(10),color,mix(color,0,.1f));
        if(on)label(out,box,symbol,c.onAccent,L"\uE73E",DT_CENTER);
    }else if(kind==Style::Nav||id==Quit){
        bool nav=kind==Style::Nav;
        drawRail(out,px(navX),px(pos->y));
        InflateRect(&box,-px(1),-px(2));
        if(over&&!on)roundBox(out,box,px(16),c.ink,CLR_INVALID,nullptr,pressed?34:20);
        if(nav){
            int index=id-Navigation;
            constexpr COLORREF hues[]={RGB(119,77,228),RGB(30,133,243),RGB(245,129,37),RGB(8,161,143)};
            constexpr PCWSTR icons[]={L"\uE790",L"\uE7F4",L"\uE8A9",L"\uECA5"};
            badge(out,rect(11,8,21,21),hues[index],icons[index],symbol,contrast);
            label(out,rect(41,0,151,navH),body,on&&contrast?c.onAccent:c.ink,title);
        }else{
            label(out,rect(10,0,24,40),glyph,c.muted,L"\uE7E8",DT_CENTER);
            label(out,rect(41,0,151,40),body,over?c.danger:c.muted,title);
        }
    }else if(kind==Style::Caption){
        drawRail(out,px(pos->x),px(pos->y));
        auto color=id==Done?RGB(255,95,87):id==Minimize?RGB(255,189,46):RGB(40,200,64);
        box=rect(3,5,14,14);
        roundBox(out,box,px(7),pressed?mix(color,0,.23f):color,mix(color,0,.17f));
        if(contrast||over||pressed||hovered==child(Minimize)||hovered==child(Done)||hovered==child(Zoom))
            label(out,r,smallFont,mix(color,0,.82f),id==Done?L"×":id==Minimize?L"−":L"+",DT_CENTER);
    }else if(kind==Style::History){
        fill(out,r,id==ClearSearch?searchFill:c.canvas);
        if(over||pressed)roundBox(out,box,px(16),c.ink,CLR_INVALID,nullptr,pressed?42:19);
        label(out,r,glyph,enabled?c.ink:mix(c.canvas,c.ink,.28f),
            id==ClearSearch?L"\uE10A":id==Back?L"\uE76B":L"\uE76C",DT_CENTER);
    }else if(kind==Style::Switch){
        fill(out,r,c.card);
        const int h=px(20),w=px(35);
        const int left=(r.right-w)/2,y=(r.bottom-h)/2;
        const float step=toggle.hwnd==control?toggle.position:std::clamp(pos->thumb.x,0.f,1.f);
        auto off=contrast?c.off:dark?RGB(100,100,105):RGB(192,193,198);
        const auto track=enabled?mix(off,accent,step):c.line;
        roundBox(out,{left,y,left+w,y+h},h/2,track);
        const int margin=px(2),extra=pressed?px(4):0;
        const int thumbX=left+margin+int(std::lround(step*(w-h-extra)));
        const int d=h-2*margin;
        RECT thumb{thumbX,y+margin,thumbX+d+extra,y+h-margin};
        if(pressed&&!contrast&&!app.opaque){
            InflateRect(&thumb,px(3),px(3));
            drawKnob(out,r,thumb,r.right,track,track,h,left);
        }else{
            auto shade=thumb;OffsetRect(&shade,0,px(1));
            roundBox(out,shade,d/2,0,CLR_INVALID,nullptr,48);
            roundBox(out,thumb,d/2,contrast?c.onAccent:enabled?RGB(255,255,255):c.off);
        }
    }else if(kind==Style::Segment){
        fill(out,r,isWidgetTab(id)?c.canvas:c.card);
        auto track=r;
        for(const auto& b:controls)if(b.style==kind&&b.page==pos->page&&b.y==pos->y){
            track.left=std::min(track.left,LONG(px(b.x)-px(pos->x)));
            track.right=std::max(track.right,LONG(px(b.x+b.w)-px(pos->x)));
        }
        roundBox(out,track,r.bottom/2,c.field,contrast?c.line:CLR_INVALID);
        InflateRect(&box,-px(2),-px(2));
        const int radius=(box.bottom-box.top)/2;
        if(!on&&(over||pressed))roundBox(out,box,radius,c.hover);
        if(pos->goal>=0){
            const int shift=int(std::lround(pos->thumb.x*dpi/96.f))-px(pos->x);
            OffsetRect(&box,shift,0);
            auto shade=box;OffsetRect(&shade,0,px(1));
            roundBox(out,shade,radius,0,CLR_INVALID,nullptr,25);
            if(pressed&&on)InflateRect(&box,-px(1),-px(1));
            roundBox(out,box,radius,contrast?c.accent:dark?RGB(109,109,114):c.card);
        }
        const auto ink=!enabled?c.off:on&&contrast?c.onAccent:c.ink;
        if(id>=WidthChoice&&id<WidthChoice+6){
            const bool wide=(id-WidthChoice)%2;
            auto shape=rect(wide?21:26,8,wide?23:12,12);
            auto color=on&&!contrast?c.accent:ink;
            roundBox(out,shape,px(3),color);
            InflateRect(&shape,-std::max(1,px(1)),-std::max(1,px(1)));
            roundBox(out,shape,px(2),on&&contrast?c.accent:on?c.card:c.field);
            auto name=r;name.left+=px(28);
            label(out,name,body,ink,title,DT_CENTER);
        }else label(out,r,isWidgetTab(id)?captionFont:body,ink,title,DT_CENTER);
    }else{
        const bool outside=id==AddShell||id==AddFile||id==Up||id==Down||id==Unpin||id==widgets::Show||
            id==widgets::ToggleAll||id==widgets::Reset||id==widgets::WeatherInfo||id==Reveal||
            id==FinishEditing||id==widgets::EditDesktop||id==Undo||id==DetailBack||id==DetailWeatherInfo;
        const auto ground=outside?c.canvas:c.card;
        fill(out,r,ground);
        auto ink=kind==Style::Danger?c.danger:c.ink;
        if(kind==Style::Link){
            box.left+=px(8);
            label(out,box,captionFont,over?c.accent:c.muted,title);
        }else{
            bool primary=kind==Style::Primary&&enabled;
            if(primary)ink=c.onAccent;
            InflateRect(&box,-px(1),-px(2));
            if(pressed)OffsetRect(&box,0,px(1));
            auto button=primary?accent:contrast?c.card:mix(ground,c.ink,dark?.13f:.068f);
            if(pressed)button=mix(button,primary?0:c.ink,.14f);
            else if(over)button=mix(button,primary?0:c.ink,.065f);
            if(!enabled)button=mix(ground,c.ink,.038f);
            roundBox(out,box,(box.bottom-box.top)/2,button,contrast?c.line:CLR_INVALID);
            if(id==DatePrevious||id==DateNext)
                label(out,box,symbol,enabled?ink:c.off,id==DatePrevious?L"\uE76B":L"\uE76C",DT_CENTER);
            else label(out,box,body,enabled?ink:c.off,title,DT_CENTER);
        }
    }
    if(GetFocus()==control && !(SendMessageW(control,WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS)){
        InflateRect(&r,-2,-2);DrawFocusRect(out,&r);
    }
}
void SettingsWindow::drawEmpty(HDC dc){
    RECT r{};GetClientRect(list,&r);
    Buffer buffer(dc,r);
    const auto& c=colors;
    fill(buffer.dc,r,dropping?c.tint:c.card);
    label(buffer.dc,rect(0,121,544,42),glyph,c.accent,L"\uE8B7",DT_CENTER);
    label(buffer.dc,rect(0,166,544,36),heading,c.ink,
          dropping?L"松开即可添加":L"将应用或快捷方式拖到这里",DT_CENTER);
    label(buffer.dc,rect(0,203,544,26),captionFont,c.muted,L"支持一次添加多个应用",DT_CENTER);
}

void SettingsWindow::drawPin(const DRAWITEMSTRUCT& item){
    if(item.itemID>=names.size())return;
    const auto& c=colors;
    RECT r=item.rcItem;
    const HDC out=item.hDC;
    bool chosen=item.itemState&ODS_SELECTED;
    fill(out,r,c.card);
    if(chosen)roundBox(out,r,px(itemRadius),contrast?c.accent:c.tint);
    else if(item.itemID+1<names.size())
        fill(out,{r.left+px(55),r.bottom-1,r.right-px(13),r.bottom},c.line);
    const auto ink=chosen&&contrast?c.onAccent:c.ink;
    const int i=int(item.itemID);
    const auto icon=app.artwork.find(paths[i]);
    int x=r.left+px(12),y=r.top+px(7);
    if(icon!=app.artwork.end() && icon->second.image)
        DrawIconEx(out,x,y,icon->second.image.get(),px(30),px(30),0,nullptr,DI_NORMAL);
    else label(out,{x,y,x+px(30),y+px(30)},glyph,ink,L"\uE8A9",DT_CENTER);
    auto box=r;
    box.left+=px(55);box.right-=px(41);
    label(out,box,body,ink,names[i]);
    label(out,{r.right-px(40),r.top,r.right-px(12),r.bottom},
        captionFont,chosen&&contrast?c.onAccent:c.muted,std::to_wstring(i+1),DT_RIGHT);
    if((item.itemState&ODS_FOCUS) && !(item.itemState&ODS_NOFOCUSRECT))DrawFocusRect(out,&r);
}

#include "SettingsDatesPaint.inl"

LRESULT CALLBACK SettingsWindow::controlProc(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR code,DWORD_PTR ref){
    auto& panel=*reinterpret_cast<SettingsWindow*>(ref);
    if(msg==WM_NCDESTROY)RemoveWindowSubclass(w,controlProc,code);
    if(!panel.ready)return DefSubclassProc(w,msg,wp,lp);
    if(w==panel.dateList)return DefSubclassProc(w,msg,wp,lp);
    if(Style(code)==Style::Calendar&&panel.dateGridInput(msg,wp,lp))return 0;
    if(w==panel.search||w==panel.dateTitle){
        const bool event=w==panel.dateTitle;
        if(msg==WM_SETFOCUS||msg==WM_KILLFOCUS){
            auto area=event?panel.rect(264,403,240,36):panel.rect(22,54,188,31);
            InvalidateRect(panel.hwnd,&area,FALSE);
            InvalidateRect(w,nullptr,FALSE);
        }
        if(msg==WM_KEYDOWN&&wp=='A'&&GetKeyState(VK_CONTROL)<0){
            SendMessageW(w,EM_SETSEL,0,-1);return 0;
        }
        if((msg==WM_PAINT||msg==WM_PRINTCLIENT)&&!GetWindowTextLengthW(w)&&GetFocus()!=w){
            RECT area{};GetClientRect(w,&area);
            PAINTSTRUCT ps{};HDC dc=msg==WM_PAINT?BeginPaint(w,&ps):HDC(wp);
            fill(dc,area,event?panel.colors.card:panel.searchFill);
            label(dc,area,panel.body,panel.colors.muted,event?L"输入特殊日期名称":L"搜索设置");
            if(msg==WM_PAINT)EndPaint(w,&ps);
            return 0;
        }
        return DefSubclassProc(w,msg,wp,lp);
    }
    const bool listBox=w==panel.list;
    if(listBox && !panel.paths.empty())return DefSubclassProc(w,msg,wp,lp);
    if(msg==WM_PAINT || msg==WM_PRINTCLIENT){
        PAINTSTRUCT ps{};
        HDC dc=msg==WM_PAINT?BeginPaint(w,&ps):HDC(wp);
        if(listBox)panel.drawEmpty(dc);
        else panel.drawButton(w,Style(code),dc);
        if(msg==WM_PAINT)EndPaint(w,&ps);
        return 0;
    }
    if(msg==WM_ERASEBKGND)return 1;
    if(!listBox){
        if(Style(code)==Style::Switch){
            auto& t=panel.toggle;
            if(msg==WM_LBUTTONDOWN){
                SetFocus(w);SetCapture(w);
                const float value=SendMessageW(w,BM_GETCHECK,0,0)==BST_CHECKED?1.f:0.f;
                if(GetCapture()==w)t={w,GET_X_LPARAM(lp),value,value,false};
                InvalidateRect(w,nullptr,FALSE);return 0;
            }
            if(t.hwnd==w){
                if(msg==WM_MOUSEMOVE||msg==WM_LBUTTONUP){
                    const int dx=GET_X_LPARAM(lp)-t.start;
                    if(msg==WM_LBUTTONUP||(wp&MK_LBUTTON)){
                        t.moved|=std::abs(dx)>panel.px(3);
                        t.position=std::clamp(t.initial+float(dx)/std::max(1,panel.px(15)),0.f,1.f);
                        InvalidateRect(w,nullptr,FALSE);
                    }
                    if(msg==WM_MOUSEMOVE)return 0;
                }
                if(msg==WM_LBUTTONUP||msg==WM_CAPTURECHANGED||msg==WM_CANCELMODE||msg==WM_KILLFOCUS){
                    RECT bounds{};GetClientRect(w,&bounds);
                    const int y=GET_Y_LPARAM(lp);
                    const bool change=msg==WM_LBUTTONUP&&y>=0&&y<bounds.bottom&&
                        (!t.moved||((t.position>=.5f)!=(t.initial>=.5f)));
                    for(auto& c:panel.controls)if(c.hwnd==w){
                        c.thumb={t.position,0};c.goal=t.initial;
                    }
                    t={};
                    if(GetCapture()==w)ReleaseCapture();
                    if(change)panel.command(GetDlgCtrlID(w));
                    panel.animate();
                    InvalidateRect(w,nullptr,FALSE);
                    if(msg==WM_LBUTTONUP)return 0;
                }
            }
        }
        if(Style(code)==Style::Slider && (msg==WM_LBUTTONDOWN||msg==WM_LBUTTONUP||msg==WM_MOUSEMOVE||
            msg==WM_LBUTTONDBLCLK||msg==WM_KEYDOWN||msg==WM_MOUSEWHEEL||msg==WM_CANCELMODE||
            msg==WM_CAPTURECHANGED||msg==WM_KILLFOCUS)){
            const int id=GetDlgCtrlID(w);
            int low=int(SendMessageW(w,TBM_GETRANGEMIN,0,0)),high=int(SendMessageW(w,TBM_GETRANGEMAX,0,0));
            int value=int(SendMessageW(w,TBM_GETPOS,0,0));
            if(msg==WM_LBUTTONDOWN){
                RECT r{};GetClientRect(w,&r);
                const int pad=panel.px(16);
                int dx=GET_X_LPARAM(lp)-pad-MulDiv(r.right-2*pad,value-low,high-low);
                SetFocus(w);SetCapture(w);
                if(GetCapture()!=w)return 0;
                panel.slide={w,value,std::abs(dx)<panel.px(13)?dx:0};
                panel.slideTo(GET_X_LPARAM(lp));
                InvalidateRect(w,nullptr,FALSE);return 0;
            }
            if(panel.slide.hwnd==w){
                if(msg==WM_MOUSEMOVE){if(wp&MK_LBUTTON)panel.slideTo(GET_X_LPARAM(lp));return 0;}
                if(msg==WM_LBUTTONUP){panel.slideTo(GET_X_LPARAM(lp));panel.finishSlide(true);return 0;}
                if(msg==WM_CANCELMODE||msg==WM_CAPTURECHANGED||msg==WM_KILLFOCUS)
                    panel.finishSlide(false);
            }
            if(msg==WM_KEYDOWN){
                switch(wp){
                case VK_HOME:value=low;break;
                case VK_END:value=high;break;
                case VK_LEFT:case VK_DOWN:--value;break;
                case VK_RIGHT:case VK_UP:++value;break;
                case VK_PRIOR:value+=5;break;
                case VK_NEXT:value-=5;break;
                case VK_ESCAPE:panel.finishSlide(false);return 0;
                default:return DefSubclassProc(w,msg,wp,lp);
                }
                panel.setScale(id,std::clamp(value,low,high));return 0;
            }
            if(msg==WM_LBUTTONDBLCLK){panel.setScale(id,100);return 0;}
            if(msg==WM_MOUSEWHEEL){
                if(GetFocus()==w)panel.setScale(id,std::clamp(value+GET_WHEEL_DELTA_WPARAM(wp)/WHEEL_DELTA,low,high));
                return 0;
            }
        }
        bool nav=Style(code)==Style::Nav;
        if(Style(code)==Style::Preview){
            POINT pt{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            if(msg==WM_LBUTTONDOWN){
                UpdateWindow(w);
                if(panel.app.desk.test)SetPropW(w,L"PreviewHit",HANDLE(INT_PTR(panel.preview.lens.right)));
            }
            const auto lens=panel.preview.lens;
            if(msg==WM_SETCURSOR){
                GetCursorPos(&pt);ScreenToClient(w,&pt);
                SetCursor(LoadCursorW(nullptr,panel.drag.active?IDC_SIZEALL:
                    PtInRect(&lens,pt)?IDC_HAND:IDC_ARROW));
                return TRUE;
            }
            if(msg==WM_LBUTTONDOWN && !PtInRect(&lens,pt))return 0;
            if(GetDlgCtrlID(w)==ClockPreview){
                if(msg==WM_LBUTTONDOWN){
                    SetFocus(w);SetCapture(w);
                    panel.clockDown=GetCapture()==w;
                    if(panel.app.desk.test)SetPropW(w,L"PreviewGrab",HANDLE(INT_PTR(panel.clockDown?1:2)));
                    panel.touch={pt.x-(lens.left+lens.right)/2,pt.y-(lens.top+lens.bottom)/2};
                    panel.animate();return 0;
                }
                if(msg==WM_MOUSEMOVE && panel.clockDown){
                    if(wp&MK_LBUTTON){
                        panel.touch={std::clamp(pt.x,lens.left,lens.right)-(lens.left+lens.right)/2,
                                     std::clamp(pt.y,lens.top,lens.bottom)-(lens.top+lens.bottom)/2};
                        InvalidateRect(w,nullptr,FALSE);
                    }
                    return 0;
                }
                if(panel.clockDown&&(msg==WM_LBUTTONUP||msg==WM_KILLFOCUS||msg==WM_CANCELMODE||
                                     msg==WM_CAPTURECHANGED)){
                    panel.clockDown=false;
                    if(panel.app.desk.test)SetPropW(w,L"PreviewGrab",HANDLE(INT_PTR(msg)));
                    if(GetCapture()==w)ReleaseCapture();
                    panel.animate();
                    if(msg==WM_LBUTTONUP)return 0;
                }
            }
            if(GetDlgCtrlID(w)==DockPreview){
                if(msg==WM_LBUTTONDOWN){
                    SetFocus(w);SetCapture(w);
                    if(GetCapture()!=w)return 0;
                    panel.drag={true,false,pt,lens,panel.app.config.x,panel.app.config.y};
                    panel.touch={pt.x-(lens.left+lens.right)/2,pt.y-(lens.top+lens.bottom)/2};
                    panel.animate();return 0;
                }
                if(panel.drag.active){
                    if(msg==WM_MOUSEMOVE){panel.positionPreview(pt);return 0;}
                    if(msg==WM_LBUTTONUP){
                        panel.positionPreview(pt);
                        RECT bounds{};GetClientRect(w,&bounds);
                        panel.finishPlacement(PtInRect(&bounds,pt)!=FALSE);return 0;
                    }
                    if(msg==WM_CANCELMODE||msg==WM_CAPTURECHANGED||msg==WM_KILLFOCUS)
                        panel.finishPlacement(false);
                }
            }
        }
        if(nav||Style(code)==Style::Preview){
            if(msg==WM_LBUTTONDOWN || (msg==WM_MOUSEMOVE && GetCapture()==w && (wp&MK_LBUTTON))){
                RECT bounds=nav?panel.rail.lens:panel.preview.lens;
                POINT contact{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
                if(nav){contact.x-=panel.px(navW/2);contact.y-=panel.px(navH/2);}
                else{contact.x-=(bounds.left+bounds.right)/2;contact.y-=(bounds.top+bounds.bottom)/2;}
                (nav?panel.navTouch:panel.touch)=contact;
                InvalidateRect(w,nullptr,FALSE);
            }
            if(msg==BM_SETSTATE||msg==WM_CAPTURECHANGED||msg==WM_CANCELMODE||
               msg==WM_LBUTTONDOWN||msg==WM_LBUTTONUP)panel.animate();
            if(msg==WM_KEYDOWN && wp==VK_SPACE)(nav?panel.navTouch:panel.touch)={};
        }
        if(msg==WM_SETCURSOR){SetCursor(LoadCursorW(nullptr,IDC_HAND));return TRUE;}
        if(Style(code)==Style::Caption&&(msg==WM_MOUSELEAVE||(msg==WM_MOUSEMOVE&&panel.hovered!=w))){
            for(auto i:{Done,Minimize,Zoom})InvalidateRect(panel.child(i),nullptr,FALSE);
        }
        if(msg==WM_MOUSEMOVE && panel.hovered!=w){
            panel.hovered=w;
            TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,w,0};
            TrackMouseEvent(&track);
            InvalidateRect(w,nullptr,FALSE);
        }
        if(msg==WM_MOUSELEAVE && panel.hovered==w){
            panel.hovered=nullptr;
            InvalidateRect(w,nullptr,FALSE);
        }
        if(msg==BM_SETSTATE||msg==WM_SETFOCUS||msg==WM_KILLFOCUS)
            InvalidateRect(w,nullptr,FALSE);
    }
    return DefSubclassProc(w,msg,wp,lp);
}
} // namespace dock

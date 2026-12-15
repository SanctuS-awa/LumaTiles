#include "GlassVisibility.h"
#include "DockLayout.h"
#include "widgets/Layout.h"
#include <dwmapi.h>
#include <array>

namespace dock {
namespace {
constexpr size_t capacity=1 + widgets::cardCount;
static_assert(capacity <= sizeof(unsigned) * 8);

struct Scan {
    std::span<const HWND> targets;
    std::array<RECT,capacity> glass{};
    unsigned pending{},visible{};
};

void trimShadow(HWND window,RECT& frame){
    wchar_t name[64]{};
    if(!GetClassNameW(window,name,ARRAYSIZE(name)))return;
    int pad=0;
    if(!wcscmp(name,L"LumaDock.Window"))pad=MulDiv(border,GetDpiForWindow(window),96);
    else if(!wcscmp(name,L"LumaWidgets.Card")){
        // Widget margins scale with the chosen size, not just monitor DPI.
        const int height=frame.bottom-frame.top;
        pad=MulDiv(height,widgets::margin,widgets::side+2*widgets::margin)-1;
    }
    if(pad>0 && 2*pad<frame.right-frame.left && 2*pad<frame.bottom-frame.top)
        InflateRect(&frame,-pad,-pad);
}

bool contains(RECT outer,RECT inner){
    return outer.left<=inner.left && outer.top<=inner.top &&
           outer.right>=inner.right && outer.bottom>=inner.bottom;
}

bool ordinaryFrame(HWND window,RECT raw,RECT& frame,int& corner,bool& shaped){
    SetLastError(ERROR_SUCCESS);
    auto ex=GetWindowLongPtrW(window,GWL_EXSTYLE);
    if((!ex && GetLastError()!=ERROR_SUCCESS) ||
       (ex&(WS_EX_TRANSPARENT|WS_EX_LAYERED|WS_EX_NOREDIRECTIONBITMAP|WS_EX_TOOLWINDOW)))return false;

    wchar_t name[80]{};
    if(!GetClassNameW(window,name,ARRAYSIZE(name)))return false;
    // Explorer's folder windows can cover glass. Desktop and taskbar hosts
    // cannot establish occlusion, even when they span the whole monitor.
    for(auto cls:{L"Progman",L"WorkerW",L"Shell_TrayWnd",L"Shell_SecondaryTrayWnd",
                  L"SHELLDLL_DefView",L"MyDockAPP",L"#32769"})
        if(!lstrcmpiW(name,cls))return false;

    DWORD cloaked{};
    if(FAILED(DwmGetWindowAttribute(window,DWMWA_CLOAKED,&cloaked,sizeof(cloaked)))||cloaked)
        return false;
    RECT visual{};
    if(FAILED(DwmGetWindowAttribute(window,DWMWA_EXTENDED_FRAME_BOUNDS,&visual,sizeof(visual)))||
       !IntersectRect(&frame,&raw,&visual))return false;

    RECT region{};
    SetLastError(ERROR_SUCCESS);
    const int kind=GetWindowRgnBox(window,&region);
    if(kind==SIMPLEREGION){
        OffsetRect(&region,raw.left,raw.top);
        if(!IntersectRect(&frame,&frame,&region))return false;
    }else if(kind==COMPLEXREGION && !wcscmp(name,L"LumaTiles.Settings")){
        DWORD pid{};
        GetWindowThreadProcessId(window,&pid);
        if(pid!=GetCurrentProcessId())return false;
        shaped=true;
    }else if(kind!=ERROR || GetLastError()!=ERROR_SUCCESS)return false;

    // DWM can cut corners out of an otherwise rectangular framed window.
    if(!IsZoomed(window)&&(GetWindowLongPtrW(window,GWL_STYLE)&(WS_CAPTION|WS_THICKFRAME)))
        corner=MulDiv(10,GetDpiForWindow(window),96);
    return true;
}

BOOL CALLBACK inspect(HWND w,LPARAM data){
    auto& scan=*reinterpret_cast<Scan*>(data);
    bool target=false;
    for(size_t i=0;i<scan.targets.size();++i)if(w==scan.targets[i]){
        scan.pending&=~(1u<<i);
        target=true;
    }
    if(target)return scan.pending!=0;
    if(!IsWindowVisible(w)||IsIconic(w))return TRUE;

    RECT raw{};
    if(!GetWindowRect(w,&raw))return TRUE;
    unsigned candidates=0;
    for(size_t i=0;i<scan.targets.size();++i)
        if((scan.pending&(1u<<i)) && contains(raw,scan.glass[i]))candidates|=1u<<i;
    if(!candidates)return TRUE;

    RECT frame{};
    int radius=0;
    bool shaped=false;
    if(!ordinaryFrame(w,raw,frame,radius,shaped))return TRUE;
    // A rounded settings window is opaque only inside its actual region.
    // Never extend this shortcut to arbitrary shaped third-party windows.
    HRGN region=nullptr;
    if(shaped){
        region=CreateRectRgn(0,0,0,0);
        if(!region)return TRUE;
        if(GetWindowRgn(w,region)!=COMPLEXREGION||OffsetRgn(region,raw.left,raw.top)==ERROR){
            DeleteObject(region);
            return TRUE;
        }
    }
    for(size_t i=0;i<scan.targets.size();++i){
        const unsigned bit=1u<<i;
        const RECT g=scan.glass[i];
        if(!(candidates&bit) || !contains(frame,g))continue;
        if(region){
            HRGN exposed=CreateRectRgnIndirect(&g);
            if(!exposed)continue;
            const int result=CombineRgn(exposed,exposed,region,RGN_DIFF);
            DeleteObject(exposed);
            if(result!=NULLREGION)continue;
        }
        const bool nearX=g.left<frame.left+radius || g.right>frame.right-radius;
        const bool nearY=g.top<frame.top+radius || g.bottom>frame.bottom-radius;
        if(nearX && nearY)continue;
        // One opaque window must cover the entire glass surface. Partial
        // bounding boxes are never accumulated across unrelated windows.
        scan.visible&=~bit;
        scan.pending&=~bit;
    }
    if(region)DeleteObject(region);
    return scan.pending!=0;
}
}

unsigned visibleGlass(std::span<const HWND> windows) noexcept {
    Scan scan{windows.first(std::min(windows.size(),capacity))};
    for(size_t i=0;i<scan.targets.size();++i){
        const HWND w=scan.targets[i];
        if(!w||!IsWindowVisible(w)||IsIconic(w))continue;
        DWORD cloaked{};
        if(SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloaked,sizeof(cloaked)))&&cloaked)
            continue;
        scan.visible|=1u<<i;
        auto& area=scan.glass[i];
        if(!GetWindowRect(w,&area)||IsRectEmpty(&area))continue;
        trimShadow(w,area);
        scan.pending|=1u<<i;
    }
    const unsigned initial=scan.visible;
    if(scan.pending && !EnumWindows(inspect,LPARAM(&scan)) && scan.pending)return initial;
    return scan.visible;
}
}

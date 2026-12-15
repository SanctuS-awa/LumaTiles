// Explicit desktop integration test. All glass and occluder windows belong to
// this process. No input synthesis, screen capture, or existing window changes.
#include "GlassVisibility.h"
#include <array>
#include <cstdio>

namespace {
constexpr auto className=L"LumaTiles.VisibilityProbe";
constexpr auto settingsClass=L"LumaTiles.Settings";
struct Fixture {
    HINSTANCE instance=GetModuleHandleW(nullptr);
    HWND owner{};
    int x{},y{};
    bool start(){
        WNDCLASSW wc{};
        wc.hInstance=instance;
        wc.lpfnWndProc=DefWindowProcW;
        wc.lpszClassName=className;
        wc.hbrBackground=GetSysColorBrush(COLOR_WINDOW);
        if(!RegisterClassW(&wc))return false;
        wc.lpszClassName=settingsClass;
        if(!RegisterClassW(&wc))return false;
        owner=CreateWindowExW(WS_EX_TOOLWINDOW,className,L"",WS_POPUP,0,0,1,1,
                              nullptr,nullptr,instance,nullptr);
        RECT r{};
        if(!owner||!SystemParametersInfoW(SPI_GETWORKAREA,0,&r,0))return false;
        x=(r.left+r.right)/2-120;
        y=(r.top+r.bottom)/2-60;
        return true;
    }
    HWND create(DWORD ex=0) const {
        return CreateWindowExW(ex,className,L"",WS_POPUP,x,y,1,1,owner,nullptr,instance,nullptr);
    }
    bool place(HWND w,int left,int top,int width,int height) const {
        return w && SetWindowPos(w,HWND_TOPMOST,x+left,y+top,width,height,
                                  SWP_NOACTIVATE|SWP_SHOWWINDOW)!=FALSE;
    }
    ~Fixture(){
        if(owner)DestroyWindow(owner); // Also destroys the owned test popups.
        UnregisterClassW(className,instance);
        UnregisterClassW(settingsClass,instance);
    }
};
}

#define CHECK(condition) do {if(!(condition)){std::printf("FAIL line %d: %s\n",__LINE__,#condition);return 1;}} while(0)
int main(){
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Fixture f;
    CHECK(f.start());
    const HWND a=f.create(),b=f.create(),hidden=f.create(),cover=f.create();
    CHECK(a&&b&&cover&&hidden);
    std::array<HWND,6> targets{a,nullptr,b,hidden,a,b};
    auto bits=[&]{return dock::visibleGlass(targets);};
    CHECK(f.place(a,20,20,64,52)&&f.place(b,140,20,64,52));
    CHECK(bits()==0b110101);
    CHECK(f.place(cover,0,0,110,100));
    CHECK(bits()==0b100100);
    CHECK(f.place(cover,0,0,240,100));
    CHECK(bits()==0);
    CHECK(f.place(b,140,20,64,52));
    CHECK(bits()==0b100100); // Only a is below the cover now.
    CHECK(f.place(cover,21,0,80,100));
    CHECK(bits()==0b110101); // The first column of a remains exposed.
    ShowWindow(cover,SW_HIDE);
    HWND translucent=f.create(WS_EX_LAYERED);
    CHECK(translucent&&SetLayeredWindowAttributes(translucent,0,128,LWA_ALPHA));
    CHECK(f.place(translucent,0,0,240,100));
    CHECK(bits()==0b110101);
    ShowWindow(translucent,SW_HIDE);

    HRGN bounds=CreateRectRgn(0,0,240,100);
    HRGN hole=CreateRectRgn(36,23,166,68);
    CHECK(bounds&&hole&&CombineRgn(bounds,bounds,hole,RGN_DIFF)==COMPLEXREGION);
    DeleteObject(hole);
    CHECK(SetWindowRgn(cover,bounds,FALSE));
    CHECK(f.place(cover,0,0,240,100));
    CHECK(bits()==0b110101); // Complex region, even though its bounding box encloses both.
    CHECK(SetWindowRgn(cover,CreateRectRgn(0,0,110,100),FALSE));
    CHECK(bits()==0b100100);
    ShowWindow(cover,SW_HIDE);
    HWND settings=CreateWindowExW(0,settingsClass,L"",WS_POPUP,0,0,1,1,f.owner,nullptr,f.instance,nullptr);
    CHECK(settings&&SetWindowRgn(settings,CreateRoundRectRgn(0,0,240,100,44,44),FALSE));
    CHECK(f.place(settings,0,0,240,100)&&bits()==0);
    CHECK(f.place(settings,20,20,240,100)&&bits()==0b010001);
    ShowWindow(settings,SW_HIDE);
    ShowWindow(a,SW_SHOWMINNOACTIVE);
    CHECK(IsIconic(a)&&bits()==0b100100);
    ShowWindow(b,SW_HIDE);
    CHECK(bits()==0);
    std::puts("PASS Z order, hidden/minimized, duplicate targets, translucent and clipped covers");
}

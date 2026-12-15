#pragma once
#include "Motion.h"
#include <windows.h>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace dock {
class App;
class ControlGlass;

// The panel owns only presentation state. Both live models remain in App.
class SettingsWindow {
    enum Id {
        AddFile=3, AddShell=4, Bottom=5, Quit=7, Wallpaper=8, Reveal=9,
        DockSize=10, Material=20, Top=30, Left, Right, WallpaperMode=40,
        Pins=1100, Up, Down, Unpin, Analog=1110, Digital, ThisMonth, Done, Minimize,
        Navigation=1200, ClockPreview=1210, DockPreview, HideDock=1220,
        Theme=1230, Accent=1240, Back=1250, Forward, Search, Zoom, ClearSearch
    };
    enum Page { Look, Dock, Apps, Widgets, All };
    enum class Style { Button, Primary, Link, Segment, Switch, Danger, Nav, Caption, Preview, Swatch, Scheme, Slider, History };
    struct Control {
        HWND hwnd;
        Style style;
        Page page;
        int x,y,w,h;
        luma::Spring thumb{};
        float goal=-1;
    };
    struct Palette {
        COLORREF canvas,card,ink,muted,line,field,accent,onAccent,tint,hover,off,danger;
    } colors{};
    static constexpr int width=836,height=590;
    static constexpr int navX=17,navY=174,navW=198,navH=37;
    static constexpr int contentX=248,contentW=560;
    static constexpr UINT_PTR springTimer=141,minuteTimer=142;
    struct Layer {
        std::unique_ptr<ControlGlass> renderer;
        std::vector<uint32_t> source,pixels;
        RECT lens{};
        int w{},h{},material=-1;
        float pressure=-1;
        POINT touch{};
        bool simplified=false;
    };
    Layer rail,preview,knob;
    std::vector<uint32_t> railBase,schemeArt;
    std::vector<Page> history;
    int historyPos=-1;
    bool enlarged=false;
    HWND search{};
    int matches=15;
    HBRUSH editBrush{};
    COLORREF accent{},searchFill{};
    struct Slide {
        HWND hwnd{};
        int initial{},grip{};
    } slide;
    struct Toggle {
        HWND hwnd{};
        int start{};
        float initial{},position{};
        bool moved=false;
    } toggle;
    int scaleOf(int id) const;
    void setScale(int id,int percent);
    void slideTo(int x);
    void finishSlide(bool save);
    void searchChanged();
    void drawScheme(HDC dc,RECT bounds,int id,bool selected,bool hover);
    void drawSlider(HDC dc,RECT bounds,HWND control,bool hover);
    void drawKnob(HDC dc,RECT bounds,RECT thumb,int progress,COLORREF track,COLORREF empty,int lineHeight,int margin);
    struct Placement {
        bool active=false,moved=false;
        POINT start{};
        RECT origin{};
        double x{},y{};
    } drag;
    luma::Spring indicator,force,navForce;
    ULONGLONG lastTick=0;
    POINT touch{},navTouch{};
    Page page=Look;
    App& app;
    HWND hwnd{},list{},hovered{};
    ULONG_PTR token{};
    HBRUSH listBrush{};
    HFONT body{},heading{},smallFont{},captionFont{},glyph{},titleFont{},brand{},digits{},symbol{};
    int dpi=96;
    bool drop=false,dropping=false,ready=false,dark=false,contrast=false,clockDown=false;
    unsigned settingsFrames=0;
    std::vector<Control> controls;
    std::vector<std::wstring> paths,names;
    int px(int dip) const {return MulDiv(dip,dpi,96);}
    RECT rect(int x,int y,int w,int h)const {return {px(x),px(y),px(x+w),px(y+h)};}
    HWND child(int id) const {return GetDlgItem(hwnd,id);}
    void create();
    void arrange(const RECT* suggested=nullptr);
    void navigate(Page next,bool focus,bool record=true);
    void showControls();
    void updateThumbs();
    void positionPreview(POINT p);
    void finishPlacement(bool commit);
    void animate();
    void tick();
    void scheduleClock();
    void appearance();
    void release();
    void draw(HDC dc);
    void drawButton(HWND control,Style style,HDC dc);
    void drawPin(const DRAWITEMSTRUCT& item);
    void drawEmpty(HDC dc);
    void drawRail(HDC dc,int left,int top);
    void drawPreview(HDC dc,RECT bounds,int id);
    void prepare(Layer& layer,RECT lens,int radius,float pressure,POINT contact);
    void updateSelection();
    void syncList();
    void editPins(int cmd);
    void command(int cmd);
    LRESULT handle(UINT,WPARAM,LPARAM);
    static LRESULT CALLBACK proc(HWND,UINT,WPARAM,LPARAM);
    static LRESULT CALLBACK controlProc(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
public:
    explicit SettingsWindow(App& owner);
    ~SettingsWindow();
    bool show();
    void close();
    void sync();
    void resetGraphics();
    unsigned glassFrames() const {return settingsFrames;}
    bool translate(MSG& msg);
};
}

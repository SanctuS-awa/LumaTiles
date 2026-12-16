#pragma once
#include "Motion.h"
#include "Startup.h"
#include <windows.h>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace luma { class Renderer; }
namespace dock {
class App;
class ControlGlass;

// The panel owns only presentation state. Both live models remain in App.
class SettingsWindow {
    enum Id {
        AddFile=3, AddShell=4, Bottom=5, Quit=7, Wallpaper=8, Reveal=9,
        DockSize=10, Material=20, Top=30, Left, Right, WallpaperMode=40,
        Pins=1100, Up, Down, Unpin, ThisMonth=1112, Done, Minimize,
        Navigation=1200, ClockPreview=1210, DockPreview, HideDock=1220,
        Theme=1230, Accent=1240, Back=1250, Forward, Search, Zoom, ClearSearch,
        WidgetTab=1300, FinishEditing=1305, WidthChoice=1310,
        DateGrid=1320, DatePrevious, DateNext, DateToday, DateTitle, DateSave,
        DateCancel, DateList, DateRemove, DateEdit,
        Component=1400, LoginStart=1406, DetailBack=1410, DetailVisible,
        DetailStack, Narrow, Wide, DetailAction, Undo=1416, DetailPrevious, DetailNext,
        TileMaterial=1420, FollowMaterial, TileInk=1422, DetailClock=1430,
        DetailRefresh=1440, DetailClear, DetailLyrics, DetailDate, DetailWeatherInfo,
        PersonalRow=1450, PersonalSwitch=1460, AccessoryPower=1470, TilePreview, Compare,
        PersonalWidth=1480, MusicLyricsFirst=1490, MusicCoverFirst
    };
    enum Page { Look, Dock, Apps, Widgets, All };
    enum class Style { Button, Primary, Link, Segment, Switch, Danger, Nav, Caption, Preview, Swatch, Scheme, Slider, History, Tint, Calendar, Disclosure };
    enum WidgetPane { General, Catalog, Profiles, Sizes, Dates };
    WidgetPane widgetPane=General;
    Page lastPage=Widgets;
    bool editingDesktop=false;
    int detail=-1;
    int detailIndex()const;
    int detailKind()const;
    int activeIndex(int row)const;
    int rowSwitch(int row)const;
    int rowButton(int row)const{return row<5?Component+row:PersonalRow+row-5;}
    int detailShift()const{return detail==4?37:detail==0||detail>=5?74:0;}
    std::wstring rowSummary(int row)const;
    static int widthRow(int id){
        return id>=WidthChoice&&id<WidthChoice+6?1+(id-WidthChoice)/2:
               id>=PersonalWidth&&id<PersonalWidth+6?5+(id-PersonalWidth)/2:-1;
    }
    bool detailControl(int id)const;
    void updateDetails();
    void drawDetails(HDC dc);
    void leaveDetail();
    bool detailCommand(int id);
    void previewTile(int percent);
    bool searchPage(Page section,PCWSTR query,WidgetPane* pane=nullptr,int* row=nullptr)const;
    static bool isWidgetTab(int id){return id>=WidgetTab&&id<FinishEditing;}
    bool libraryPane()const{return widgetPane==Catalog||widgetPane==Profiles;}
    struct WidgetRow { int kind; PCWSTR title,icon; COLORREF hue; };
    static constexpr WidgetRow widgetRows[]={
        {0,L"时钟",L"\uE823",RGB(69,75,89)},
        {1,L"日历与提醒事项",L"\uE787",RGB(241,73,77)},
        {3,L"天气",L"\uE706",RGB(26,151,237)},
        {5,L"系统状态与电池",L"\uE7F4",RGB(25,166,113)},
        {4,L"网易云音乐",L"\uE8D6",RGB(232,51,88)},
        {7,L"文件暂存架",L"\uE8B7",RGB(68,135,222)},
        {8,L"照片",L"\uE91B",RGB(147,99,223)},
        {9,L"快速便签",L"\uE70B",RGB(235,158,32)}
    };
    bool groupWide(int index)const;
    int weatherPage()const;
    HWND dateTitle{},dateList{};
    SYSTEMTIME selectedDay{};
    int editingDate=-1;
    bool confirmDelete=false;
    void resetDateEditor();
    void changeMonth(int delta);
    void selectDay(int day);
    bool dateGridInput(UINT msg,WPARAM wp,LPARAM lp);
    void updateDateActions();
    void dateCommand(int id);
    void drawDateGrid(HWND w,HDC out);
    void drawDateRow(const DRAWITEMSTRUCT& item);
    void drawWidgetPane(HDC out);
    std::wstring dateName() const;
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
    // The sidebar follows the window inset. Groups and their nested items
    // use the next two sizes. Tracks and knobs remain true capsules.
    static constexpr int windowRadius=27,railInset=9,railRadius=windowRadius-railInset;
    static constexpr int groupRadius=14,itemRadius=8;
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
    struct PreviewState {
        int kind=-1,material=0,ink=0;
        bool comparing=false,musicCover=false;
        std::shared_ptr<luma::Renderer> renderer;
        HWND host{};
        SIZE extent{};
        ULONGLONG lastFrame=0;
    } live;
    void alignPreview();
    void comparePreview(bool original);
    bool drawLivePreview(HWND control,RECT bounds);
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
    struct ScaledIcon {
        std::unique_ptr<HICON__,decltype(&DestroyIcon)> image{nullptr,DestroyIcon};
        int pixels{};
    } logo,smallIcon;
    HFONT body{},heading{},smallFont{},captionFont{},glyph{},titleFont{},brand{},symbol{};
    int dpi=96;
    bool drop=false,dropping=false,ready=false,dark=false,contrast=false,clockDown=false;
    startup::Mode loginMode=startup::Mode::Off;
    unsigned settingsFrames=0;
    std::vector<Control> controls;
    std::vector<std::wstring> paths,names;
    int px(int dip) const {return MulDiv(dip,dpi,96);}
    RECT rect(int x,int y,int w,int h)const {return {px(x),px(y),px(x+w),px(y+h)};}
    HWND child(int id) const {return GetDlgItem(hwnd,id);}
    void create();
    void applyContour();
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
    void drawDockPreview(HDC dc,RECT bounds);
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
    void refreshLogin();
    void focusLibrary();
    void editDesktop();
    void showComponent(int row);
    void leaveLibrary();
    void focusMaterial();
    void close();
    void sync();
    void refreshPreview();
    void cardPresented(int index);
    void resetGraphics();
    unsigned glassFrames() const {return settingsFrames;}
    bool translate(MSG& msg);
};
}

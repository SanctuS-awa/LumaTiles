#pragma once
#include "DockLayout.h"
#include "DockWork.h"
#include "DockVisual.h"
#include "SettingsWindow.h"
#include "WallpaperWatch.h"
#include "WallpaperFeed.h"
#include "Edge.h"
#include "DesktopPower.h"
#include "widgets/App.h"
#include "Backdrop.h"
#include <commctrl.h>
#include <shellapi.h>
#include <chrono>
#include <map>
#include <string>

namespace dock {
using Clock=std::chrono::steady_clock;
using Paths=std::vector<std::wstring>;

struct Entry {
    luma::Spring x,zoom,press;
};
struct Gesture {
    enum Phase { Idle, Pressed, Moving, Sorting } phase=Idle;
    POINT down{},last{};
    HWND foreground{};
    bool physical=false;
    int source=-1,dest=-1;
    float dx=0,dy=0;
    Snap horizontal,vertical;
    explicit operator bool() const {return phase!=Idle;}
};

class App {
    friend class SettingsWindow;
    static constexpr UINT trayEvent=WM_APP+10, wake=WM_APP+51;
    static constexpr UINT_PTR watch=1,refresh=2,hint=3,recover=4,dismiss=5;
    static constexpr UINT_PTR checkSource=6,reloadSource=7,sampleLayer=8;
    static constexpr UINT_PTR retryTray=9,retryEdge=10,migrateStartup=11,settleDesktop=12;
    static constexpr UINT_PTR settlePower=13;
    static constexpr DWORD flags=SWP_NOACTIVATE|SWP_NOZORDER;
    static constexpr DWORD stack=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE;
    HWND window{},tip{};
    HWND keyReturn{},wallpaperHost{};
    UINT_PTR revision=1;
    HINSTANCE instance=GetModuleHandleW(nullptr);
    HANDLE singleton{};
    std::wstring folder,identity,tipText;
    bool isolated=false,stats=false,closing=false,active=false,oleDrop=false;
    NOTIFYICONDATAW tray{sizeof(tray)};
    bool trayV4=false,migrationPending=false;
    UINT taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
    Config config;
    Work work;
    std::map<std::wstring,Artwork> artwork;
    std::vector<Entry> entries;
    Entry gear;
    Layout layout;
    HMONITOR monitor{};
    MONITORINFOEXW display{};
    luma::Edge edge;
    luma::edge::Surface::Side side=luma::edge::Surface::Bottom;
    luma::Settings settings;
    widgets::App desk{settings};
    SettingsWindow panel{*this};
    luma::Pose pose;
    luma::Backdrop background;
    std::unique_ptr<luma::Renderer> gpu;
    std::unique_ptr<DockVisual> visual;
    bool reduced=false,contrast=false,opaque=false;
    DesktopPower power;
    HPOWERNOTIFY displayNotice{},sourceNotice{};
    bool layer=false,raised=false,full=false,policyBusy=false,manual=false;
    bool dirty=true,animating=false,modal=false,hover=false,keys=false;
    int hot=-1,focus=0,insert=-1;
    Gesture gesture;
    Clock::time_point previous=Clock::now();
    unsigned loads=0,resets=0,reads=0;
    WallpaperWatch sources;
    WallpaperFeed feed;
    WallpaperCadence cadence;
    std::array<HWND,1+widgets::maxCards> previousTargets{};
    ULONGLONG nextVisibility{};
    unsigned visibleMask{},generation=1,samples{},uploads{},misses{},pauses{};
    ULONGLONG readTime{},uploadPixels{};
    void wallpaperModeChanged();
    void requestFrame();
    void acceptFrame();
    ULONGLONG firstSignal{},lastRead{};
    bool retried=false;
    bool wallpaperDirty=true;
    bool busy() const {return gesture||modal||insert>=0||keys;}
    bool blocked() const {return power.paused()||full;}
    void powerEvent(DesktopPower::Event event);
    void refreshDesktop(bool settling);
    int count() const {return int(config.paths.size());}
    void preferences();
    void rebuild(bool warp);
    void recoverGraphics(bool warp);
    void measure(HMONITOR m);
    void place(bool home=false);
    void moveWindow(POINT p);
    void syncEdge();
    bool ensureEdge();
    void setHidden(bool hidden);
    void policy();
    void reveal();
    void lower();
    void paint();
    void syncWallpaper(bool manualRequest=false);
    void queueWallpaper(UINT delay);
    void refreshWallpaper(bool manualRequest=false);
    void writeStats(const wchar_t* name);
    void loop();
    void icons();
    void arranged();
    void changed();
    void selectMaterial(int index);
    void setGlassPercent(int percent,bool commit);
    void add(Paths paths,int where);
    void open(int index);
    void choose(bool installed, HWND owner=nullptr);
    void showSettings();
    void anchor(luma::edge::Surface::Side edgeSide);
    void remove(int index);
    void notify(const wchar_t* message,bool sound=false);
    void trayIcon();
    void menu(POINT screen,int index,bool fromTray=false);
    std::wstring title(int index) const;
    void showTip();
    void hideTip();
    void move(POINT p);
    int hit(POINT p) const;
    void begin(POINT p);
    void finish(bool cancel);
    void cancel();
    void watchDrag();
    void keyboard(bool enter);
    void key(WPARAM code);
    void dropFiles(HDROP drop);
    LRESULT handle(UINT,WPARAM,LPARAM);
    static LRESULT CALLBACK proc(HWND,UINT,WPARAM,LPARAM);
public:
    int run();
    ~App();
};
}

#pragma once
#include "Layout.h"
#include "Presentation.h"
#include "Backdrop.h"
#include "Storage.h"
#include "WidgetArt.h"
#include "Weather.h"
#include <shellapi.h>
#include <chrono>
#include <map>
#include <memory>
#include <functional>

namespace widgets {
using namespace std::chrono;
namespace fs=std::filesystem;
constexpr UINT changed=WM_APP+12;
constexpr UINT_PTR tick=1, refresh=2, settle=3, watchdog=4, forecastTimer=5;
constexpr UINT stackFlags=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE;
enum Command:int {
    AddItem=95,EditItem,RemoveItem,ToggleDisplay,Focus,OpenSettings=100,
    ShowCard=200,Show=203,ToggleAll=204,Reset,Lock,Refresh,
    ShowWeather=208,ChooseCity,ClearCity,UpdateWeather,WeatherInfo,Ink=300,Size=400
};
constexpr int showCommand(int id){return id==3?ShowWeather:ShowCard+id;}
constexpr wchar_t windowClass[]=L"LumaWidgets.Card";
constexpr const wchar_t* names[]={L"LumaWidgets.Clock",L"LumaWidgets.Calendar",L"LumaWidgets.Tasks",L"LumaWidgets.Weather"};
constexpr const wchar_t* labels[]={L"时钟",L"日历",L"提醒事项",L"天气"};
struct App;
struct Card {
    App* app{};
    int id{};
    HWND hwnd{};
    HMONITOR monitor{};
    MONITORINFOEXW info{};
    Layout layout;
    POINT pos{};
    luma::Shape shape{};
    luma::Pose pose{};
    std::unique_ptr<luma::Renderer> gpu;
    View view;
    std::wstring weatherStatus;
    bool dirty=true, moving=false, over=false, held=false, dragged=false, keyMode=false;
    POINT grab{};
    float gripX=0,gripY=0;
    HWND previousForeground{},returnFocus{};
    steady_clock::time_point last{};
    int wheel=0;
    void locate(HMONITOR m);
    void moveTo(POINT p);
    void place();
    void draw();
    void closeGesture(bool commit);
    void pointer(POINT local);
    int target(POINT local) const;
    bool inside(POINT local) const;
    void activate(int action);
    void keyboard(WPARAM key);
    void restoreFocus();
    void page(int count);
    void menu(POINT screen,int task=-1);
    void command(int cmd,int task=-1,HWND owner=nullptr);
    LRESULT event(UINT msg,WPARAM w,LPARAM l);
    static LRESULT CALLBACK proc(HWND,UINT,WPARAM,LPARAM);
};
struct App {
    explicit App(const luma::Settings& source):glass(source){}
    const luma::Settings& glass;
    State state;
    fs::path folder;
    HWND dock{};
    std::function<luma::Backdrop*(HMONITOR)> sharedWallpaper;
    std::function<void(const wchar_t*)> warn;
    std::function<void()> preferencesChanged;
    std::array<Card,cardCount> cards;
    WeatherController weather;
    std::map<HMONITOR,std::unique_ptr<luma::Backdrop>> backgrounds;
    UINT taskbar=RegisterWindowMessageW(L"TaskbarCreated");
    bool test=false,preview=false,awake=false,modal=false,locked=false,raised=false;
    HMONITOR fullscreen{};
    bool opaque=false,contrast=false,reduced=false;
    HWINEVENTHOOK events{};
    int rebuilds=0;
    HWND root()const{return cards[0].hwnd;}
    void preferences();
    void resetGraphics(luma::Renderer& renderer);
    void refreshAll(bool reload);
    void setZoom(int percent);
    void clock();
    void save();
    void notifyPreferences() const {if(preferencesChanged)preferencesChanged();}
    void raise(HWND below=HWND_TOP);
    void restoreDesktop();
    void report(const wchar_t*);
    void mount(HWND host,const fs::path& directory,luma::Renderer& renderer,bool isolatedTest,bool proof);
    void stop();
    void pause(bool sleeping,HMONITOR fullscreenDisplay);
    void addMenu(HMENU parent);
    void addMaterialMenu(HMENU parent)const;
    bool handle(int action);
    void settingsCommand(int action,HWND owner);
    DWORD collect(HANDLE* ready,Card** pending);
    ~App();
};
} // namespace widgets

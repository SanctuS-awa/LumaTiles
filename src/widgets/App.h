#pragma once
#include "Layout.h"
#include "Presentation.h"
#include "Backdrop.h"
#include "Storage.h"
#include "WidgetArt.h"
#include "Weather.h"
#include "Music.h"
#include "Personal.h"
#include "EditGrid.h"
#include "Library.h"
#include "Elastic.h"
#include "Atmosphere.h"
#include "DepthMotion.h"
#include "StackRules.h"
#include <deque>
#include <shellapi.h>
#include <chrono>
#include <map>
#include <memory>
#include <functional>

namespace widgets {
using namespace std::chrono;
namespace fs=std::filesystem;
constexpr UINT changed=WM_APP+12;
constexpr UINT_PTR tick=1, refresh=2, settle=3, watchdog=4, forecastTimer=5, musicTimer=6;
constexpr UINT musicChanged=WM_APP+13;
constexpr UINT endEntry=WM_APP+14;
constexpr UINT_PTR caretTimer=7;
constexpr UINT_PTR ambientTimer=8;
constexpr UINT_PTR smartTimer=9;
constexpr UINT_PTR desktopTimer=10;
constexpr UINT_PTR desktopFrameTimer=11;
constexpr UINT stackFlags=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE;
enum Command:int {
    OpenMaterial=94,AddItem=95,EditItem,RemoveItem,ToggleDisplay,Focus,OpenSettings=100,
    ShowCard=200,Show=203,ToggleAll=204,Reset,Lock,Refresh,
    ShowWeather=208,ChooseCity,ClearCity,UpdateWeather,WeatherInfo,
    ShowMusic=213,MusicOptions,MusicOnline,TaskTint=216,
    ShowDevices=239,EditDesktop=240,HideCard,ChangeWidth,UndoLayout,WeatherSettings,
    ShowShelf=246,ShowPhotos,ShowNote,Ink=300,Size=400
};
constexpr int showCommand(int id){return id==4?ShowMusic:id==3?ShowWeather:ShowCard+id;}
constexpr wchar_t windowClass[]=L"LumaWidgets.Card";
constexpr const wchar_t* names[]={L"LumaWidgets.Clock",L"LumaWidgets.Calendar",L"LumaWidgets.Tasks",L"LumaWidgets.Weather",L"LumaWidgets.Music",L"LumaWidgets.System",L"LumaWidgets.Battery",L"LumaWidgets.Shelf",L"LumaWidgets.Photos",L"LumaWidgets.Note"};
constexpr const wchar_t* labels[]={L"时钟",L"日历",L"提醒事项",L"天气",L"网易云音乐",L"系统状态",L"电池",L"文件暂存架",L"照片",L"快速便签"};
static_assert(std::size(names)==kindCount&&std::size(labels)==kindCount);
struct App;
struct Card {
    App* app{};
    int id{}; // Kind, stable across instances
    int index{}; // Position in App::cards and State::slot
    WeatherController weather;
    Elastic elastic;
    Reveal reveal;
    void appear(bool replacement=false);
    DepthMotion depth;
    WeatherLayer climate;
    Condensation condensation;
    ULONGLONG nextWeatherFrame=0;
    bool hasSurface=false;
    bool& digital();
    bool& wideFlag();
    const std::wstring& city() const;
    int editAction(POINT local) const;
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
    POINT grab{},drop{};
    float gripX=0,gripY=0;
    HWND previousForeground{},returnFocus{};
    steady_clock::time_point last{};
    int wheel=0;
    StackTiming timing;
    ULONGLONG keepLoadUntil=0;
    std::unique_ptr<PageTurn> previousPage;
    ULONGLONG slideStarted=0;
    int slideDirection=1;
    HWND retiring{};
    HWND edit{};
    HFONT editFont{};
    std::shared_ptr<Card*> dropRegistration;
    void beginNote();
    void layoutNote();
    void readNote();
    void finishNote(bool accept,bool restore);
    bool composing=false;
    std::wstring taskDraft; // Never written to the saved task list on Escape.
    void beginEntry(int index,HWND owner);
    void layoutEntry();
    void readEntry();
    void finishEntry(bool accept,bool restore=true);
    int commitOtherEntries(int task);
    static LRESULT CALLBACK editProc(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
    void locate(HMONITOR m);
    void moveTo(POINT p);
    void place(bool resizing=false);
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
    std::function<void()> timerFinished;
    std::function<void()> preferencesChanged;
    std::deque<Card> cards=std::deque<Card>(cardCount);
    WeatherController& weather=cards[3].weather;
    Library library;
    int libraryTheme=0,libraryAccent=0;
    GridOverlay grid;
    Telemetry telemetry;
    ULONGLONG weatherEpoch=0;
    ULONGLONG nextSample=0,nextExposure=0;
    unsigned exposedMask=0;
    bool samplingLoad=false,samplingPower=false;
    void ambient(bool checkExposure=false);
    std::function<void()> leaveEditor;
    bool editing=false;
    struct Placement {
        HMONITOR monitor{};
        MONITORINFOEXW info{};
        Layout layout{};
        GridPlan plan{};
    };
    Placement placement(Kind kind,bool large,POINT screen,int moving);
    void commitPlacement(int index,const Placement& dest);
    void previewMove(Card& card,POINT screen,bool commit);
    void cancelDrag();
    void createCard(int index,Kind kind);
    // DXGI can dispatch sent Win32 messages during Present/ResizeBuffers.
    // Destruction and compaction are only safe between frame batches.
    std::deque<std::function<void()>> editorChanges;
    void flushEditorChanges();
    void restoreProfile(const Profile& profile,bool undo=false);
    std::deque<Profile> undoLayouts;
    void rememberLayout(Profile prior);
    void undoLayout();
    void selectClock(int page);
    void setDesktopHidden(bool hidden);
    void editInPlace(HWND parent);
    HWND editorHost{};
    int previewGlass=-1,previewKind=-1;
    void resizeWidget(int index);
    void beginEditing();
    void embedEditor(HWND parent,RECT bounds,int dpi,bool profiles);
    void toggleGroup(int index,HWND owner=nullptr,const Profile* history=nullptr);
    void hideCard(int index);
    void toggleStack(int index);
    void turnStack(int group,int page,int direction,bool manual);
    bool cycleStack(int index,int direction,bool fromSettings=false);
    int activeCard(int index)const;
    bool shown(int index)const;
    PCWSTR displayTitle(int index,PCWSTR title)const;
    bool displayDigital()const;
    void syncStacks();
    void resizeStack(int index,bool large);
    void scheduleStacks();
    void smartStacks();
    void endEditing(bool notify=true,bool keepPanel=false);
    bool saveProfile(std::wstring name);
    void applyProfile(int index);
    void deleteProfile(int index);
    bool visibleKind(Kind kind) const;
    MusicController music;
    PersonalController personal;
    void choosePhotoFolder(HWND owner);
    void clearPhotoFolder();
    std::wstring photoFolder()const{return personal.folder;}
    void clearShelf();
    int shelfCount()const{return int(personal.shelf.files.size());}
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
    void refreshAll(bool reload,int resizing=-1);
    void setZoom(int percent);
    bool resolveOverlaps(bool persist);
    void setWide(Kind kind,bool wideCard);
    int ensurePersonal(Kind kind);
    void togglePersonal(Kind kind,HWND owner=nullptr);
    void setAccessoryPower(bool enabled);
    void clock();
    Countdown countdown;
    void countdownAction(int action,int draft=-1);
    void saveCountdown();
    void save();
    void notifyPreferences() const {if(preferencesChanged)preferencesChanged();}
    void raise(HWND below=HWND_TOP);
    std::function<void(HWND)> desktopChanged;
    bool desktopActive=false;
    void restoreDesktop(bool settled=false);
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

#include "../src/widgets/Storage.h"
#include "../src/widgets/Layout.h"
#include "../src/DockShell.h"
#include "TaskRecording.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>

// Integration test for the shipping executable. Every HWND is scoped to the
// process we started. Do not move the real pointer or generate global input.
namespace {
namespace fs = std::filesystem;
using widgets::State;
using namespace std::chrono_literals;
constexpr auto clockName = L"LumaWidgets.Clock";
constexpr auto digitalName = L"LumaWidgets.Clock.7";
constexpr auto calendarName = L"LumaWidgets.Calendar";
constexpr auto tasksName = L"LumaWidgets.Tasks";
constexpr auto weatherName = L"LumaWidgets.Weather";
constexpr auto musicName = L"LumaWidgets.Music";
constexpr UINT musicCommand = 213;
constexpr UINT weatherCommand = 208;
constexpr UINT chooseCityCommand = 209;
constexpr UINT clearCityCommand = 210;
constexpr auto cardClass = L"LumaWidgets.Card";
constexpr auto dockClass = L"LumaDock.Window";
constexpr auto reminder = L"下午四点整理书架与相册";
constexpr auto updated = L"周末整理书架与相册";
constexpr UINT focusCommand = 99;
std::ofstream logFile;

void note(const std::string& msg) {
    std::cout << msg << std::endl;
    if (logFile.is_open()) logFile << msg << std::endl;
}
void require(bool ok, const char* where) {
    if (!ok) throw std::runtime_error(where);
}
struct Finder {
    DWORD pid;
    const wchar_t* cls;
    const wchar_t* title;
    HWND found{};
    static BOOL CALLBACK scan(HWND w, LPARAM p) {
        auto& f = *reinterpret_cast<Finder*>(p);
        DWORD id = 0;
        GetWindowThreadProcessId(w, &id);
        if (id != f.pid || !IsWindowVisible(w)) return TRUE;
        wchar_t clsName[128]{}, caption[128]{};
        GetClassNameW(w, clsName, 128);
        if (wcscmp(f.cls, clsName)) return TRUE;
        GetWindowTextW(w, caption, 128);
        if (f.title && wcscmp(f.title, caption)) return TRUE;
        f.found = w;
        return FALSE;
    }
};
struct Process {
    const fs::path& dir;
    HANDLE process{};
    DWORD pid{};
    bool opticalPreview=false;
    explicit Process(const fs::path& folder) : dir(folder) {}
    Process(const Process&) = delete;
    Process& operator=(const Process&) = delete;
    ~Process() {
        if (!process) return;
        if (auto w = dock()) PostMessageW(w, WM_CLOSE, 0, 0);
        if (WaitForSingleObject(process, 2000) == WAIT_TIMEOUT) {
            TerminateProcess(process, 2);
            WaitForSingleObject(process, 1000);
        }
        CloseHandle(process);
    }
    void launch(const fs::path& exe,bool preview=false,bool login=false) {
        std::wstring cmd = L"\"" + exe.wstring() + L"\" \"--data-dir=" +
                           dir.wstring() + L"\" --test";
        opticalPreview=preview;
        if(preview)cmd+=L" --preview";
        if(login)cmd+=L" --startup";
        STARTUPINFOW si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        require(CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                               0, nullptr, exe.parent_path().c_str(), &si, &pi) != FALSE,
                "CreateProcess");
        CloseHandle(pi.hThread);
        process = pi.hProcess;
        pid = pi.dwProcessId;
        note("Launched PID " + std::to_string(pid));
        until("Dock and visible cards in the same PID", [&]{ return dock() && allCards(); }, 20s);
        Sleep(200);
        checkDock(dock());
        note("PASS Dock and visible pages owned by PID " + std::to_string(pid));
    }
    HWND find(PCWSTR name, PCWSTR cls=cardClass) const {
        if (!process || WaitForSingleObject(process, 0) != WAIT_TIMEOUT) return nullptr;
        Finder f{pid, cls, name};
        EnumWindows(Finder::scan, reinterpret_cast<LPARAM>(&f));
        return f.found;
    }
    HWND dock() const { return find(nullptr, dockClass); }
    HWND one(PCWSTR a,PCWSTR b)const{
        const auto first=find(a),second=find(b);
        return first&&second?nullptr:first?first:second;
    }
    HWND clockPage()const{return one(clockName,digitalName);}
    HWND agendaPage()const{return one(calendarName,tasksName);}
    bool allCards() const {
        if(opticalPreview)
            return find(clockName)&&find(calendarName)&&find(tasksName)&&find(weatherName)&&find(musicName);
        return clockPage()&&agendaPage()&&find(weatherName)&&find(musicName);
    }
    HWND showAgenda(PCWSTR name) const {
        if(!find(name))post(agendaPage(),WM_MOUSEWHEEL,MAKEWPARAM(0,-WHEEL_DELTA));
        until("agenda page rendered",[&]{
            HWND w=find(name);
            return w&&w==agendaPage()&&GetPropW(w,L"GlassFrame")&&!GetPropW(w,L"StackSliding");
        });
        return find(name);
    }
    void checkDock(HWND expected) const {
        require(owns(expected) && expected == dock() && !IsIconic(expected), "Dock still visible");
        DWORD_PTR reply{};
        require(SendMessageTimeoutW(expected, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 2000, &reply) != 0,
                "Dock still responsive");
    }
    bool owns(HWND w) const {
        DWORD id = 0;
        return w && GetWindowThreadProcessId(w, &id) && id == pid &&
               WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    }
    void post(HWND w, UINT msg, WPARAM wp=0, LPARAM lp=0) const {
        require(owns(w) && PostMessageW(w, msg, wp, lp), "PostMessage to owned child");
    }
    template<class Predicate> void until(const char* what, Predicate predicate,
                                         std::chrono::milliseconds timeout=4s) const {
        const auto end = std::chrono::steady_clock::now() + timeout;
        do {
            if (predicate()) return;
            require(WaitForSingleObject(process, 30) == WAIT_TIMEOUT, "unexpected child exit");
        } while (std::chrono::steady_clock::now() < end);
        throw std::runtime_error(std::string("timeout: ") + what);
    }
    template<class Predicate> State expect(const char* what, Predicate predicate) const {
        State state;
        until(what, [&] { return widgets::loadState(dir, state) && predicate(state); });
        note(std::string("PASS ") + what);
        return state;
    }
    // GlassPreset is written by each --test window after presenting the frame.
    // Its value is one-based so a missing property never passes as preset 0.
    void expectGlass(int preset, const char* description) const {
        const std::string name = std::string(description) + " glass preset " + std::to_string(preset);
        note("Checking " + name);
        // A covered Dock sleeps. Reveal only this test instance before
        // checking the preset from its most recently presented frame.
        post(dock(), WM_APP + 51);
        until("shared preset presented and persisted", [&] {
            for (HWND w : {dock(),clockPage(),agendaPage(),find(weatherName),find(musicName)}) {
                if (!owns(w) || reinterpret_cast<INT_PTR>(GetPropW(w, L"GlassPreset")) != preset+1)
                    return false;
            }
            ::dock::Config config;
            return ::dock::load(dir.wstring(), config) && config.material == preset;
        });
        note("PASS " + name + " on Dock and all visible primary pages, saved to Dock config");
    }
    void setGlass(HWND source, int preset, const char* description) const {
        post(source, WM_COMMAND, WPARAM(20 + preset));
        expectGlass(preset, description);
    }
    void close() {
        post(dock(), WM_CLOSE);
        require(WaitForSingleObject(process, 8000) == WAIT_OBJECT_0, "normal shutdown timed out");
        DWORD status{};
        require(GetExitCodeProcess(process, &status) && !status, "child exit code");
        CloseHandle(process);
        process = nullptr;
        note("PASS normal shutdown");
    }
    static RECT rect(HWND w) {
        RECT r{};
        require(GetWindowRect(w, &r) != FALSE, "GetWindowRect");
        return r;
    }
    void dimensions(HWND w, int index, const State& state={}) const {
        auto r = rect(w);
        auto dpi = GetDpiForWindow(w);
        MONITORINFO mi{};
        mi.cbSize=sizeof mi;
        require(dpi && GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &mi),
                "card monitor and DPI");
        // Default layout may be scaled down to fit short or very high DPI displays.
        const auto layout = widgets::measure(mi.rcWork,dpi,state,widgets::Kind(index));
        note("Window " + std::to_string(r.left) + "," + std::to_string(r.top) + " " +
             std::to_string(r.right-r.left) + "x" + std::to_string(r.bottom-r.top) + " dpi=" +
             std::to_string(dpi));
        require(std::abs(r.right - r.left - layout.width()) <= 2 &&
                std::abs(r.bottom - r.top - layout.height()) <= 2, "widget dimensions");
    }
    static LPARAM at(HWND w, int x, int y) {
        const auto r=rect(w);
        const int pixels=r.bottom-r.top;
        constexpr int extent=widgets::side+2*widgets::margin;
        return MAKELPARAM(MulDiv(x+widgets::margin,pixels,extent),
                          MulDiv(y+widgets::margin,pixels,extent));
    }
    void click(HWND w, int x, int y) const {
        auto point = at(w, x, y);
        post(w, WM_MOUSEMOVE, 0, point);
        Sleep(60);
        // Queue the pair together so incidental hardware motion during
        // capture cannot turn a synthetic click into a drag.
        post(w, WM_LBUTTONDOWN, MK_LBUTTON, point);
        post(w, WM_LBUTTONUP, 0, point);
    }
    // This property is set by the private --test instance only. A missing
    // property or a hidden widget cannot count as evidence of an idle frame.
    void expectWeatherIdle(const char* stage) const {
        auto idle=[&]{
            const HWND card=find(weatherName);
            return owns(card) && reinterpret_cast<INT_PTR>(GetPropW(card,L"WeatherIdle"))==1 &&
                   !GetPropW(card,L"WeatherReady");
        };
        until(stage,idle);
        // Include two former polling intervals to catch delayed loading.
        for(int i=0;i<8;++i){
            Sleep(45);
            require(idle(),stage);
        }
        note(std::string("PASS weather idle, no city or forecast: ")+stage);
    }
    void exerciseMusic() const {
        HWND panel=dock();
        RECT body=rect(find(musicName));
        int pad=MulDiv(widgets::margin,body.bottom-body.top,widgets::side+2*widgets::margin);
        InflateRect(&body,-pad,-pad);
        for(auto sibling:{clockPage(),agendaPage(),find(weatherName)}){
            RECT r=rect(sibling),overlap{};
            InflateRect(&r,-pad,-pad);
            require(!IntersectRect(&overlap,&body,&r),"music body overlaps another card");
        }
        post(panel, WM_COMMAND, musicCommand);
        until("hide only music", [&]{return !find(musicName);});
        require(clockPage()&&agendaPage()&&find(weatherName),"music hidden independently");
        expect("hide music and keep online lyrics off", [](const State& s){return !s.slots[4].visible && !s.musicOnline;});
        post(panel, WM_COMMAND, musicCommand);
        until("restore music", [&]{return allCards();});
        expect("restore music", [](const State& s){return s.slots[4].visible && !s.musicOnline;});
    }
    HWND weatherSettings(int command) const {
        post(dock(),WM_COMMAND,100);
        HWND settings{};
        until("open Settings",[&]{
            settings=find(nullptr,L"LumaTiles.Settings");
            return owns(settings)&&owns(GetDlgItem(settings,1203));
        });
        auto button=[&](int id){
            HWND control{};
            until("weather settings control",[&]{
                control=GetDlgItem(settings,id);
                return owns(control)&&IsWindowVisible(control)&&IsWindowEnabled(control);
            });
            post(control,BM_CLICK);
        };
        button(1203); // Widgets
        button(1300); // General
        button(1402); // Weather detail
        button(command==chooseCityCommand?1415:1441);
        return settings;
    }
    void passiveWeather(bool wide) const {
        const auto weather=find(weatherName);
        click(weather,wide?103:43,28);
        click(weather,wide?widgets::wide/2:widgets::side/2,widgets::side/2);
        post(weather,WM_COMMAND,chooseCityCommand);
        Sleep(160);
        require(!find(L"设置天气城市",L"#32770")&&!find(nullptr,L"LumaTiles.Settings"),
                "weather card must not open a city picker or Settings");
        note("PASS weather clicks on name and body leave city editor closed");
    }
    void exerciseWeather() const {
        HWND panel=dock();
        const auto tasks=rect(agendaPage()), weather=rect(find(weatherName));
        require(weather.right-weather.left==tasks.right-tasks.left &&
                weather.bottom-weather.top==tasks.bottom-tasks.top,"weather size matches reminders");
        // A floating Dock can displace the weather widget into the next column.
        int pad=MulDiv(widgets::margin,weather.bottom-weather.top,widgets::side+2*widgets::margin);
        RECT body=weather;
        InflateRect(&body,-pad,-pad);
        for(auto sibling:{clockPage(),agendaPage()}){
            RECT r=rect(sibling),overlap{};
            InflateRect(&r,-pad,-pad);
            require(!IntersectRect(&overlap,&body,&r),"weather body overlaps another card");
        }
        post(panel, WM_COMMAND, weatherCommand);
        until("hide weather alone", [&]{return !find(weatherName);});
        require(clockPage()&&agendaPage()&&find(musicName),"only weather hidden");
        expect("Dock hides weather", [](const State& s){return !s.slots[3].visible && s.city.empty();});
        checkDock(panel);
        post(panel, WM_COMMAND, weatherCommand);
        until("restore weather", [&]{return allCards();});
        expect("Dock restores weather", [](const State& s){return s.slots[3].visible && s.city.empty();});
        expectWeatherIdle("weather hidden and restored");
        // Do not type, submit, or resolve a location in this offline test.
        passiveWeather(true);
        const auto settings=weatherSettings(chooseCityCommand);
        HWND dialog{}, cancel{};
        until("city dialog", [&]{
            dialog=find(L"设置天气城市", L"#32770");
            cancel=dialog ? GetDlgItem(dialog,IDCANCEL) : nullptr;
            return owns(cancel) && IsWindowEnabled(cancel);
        });
        post(dialog,WM_COMMAND,MAKEWPARAM(IDCANCEL,BN_CLICKED),reinterpret_cast<LPARAM>(cancel));
        until("city dialog dismissed", [&]{return !owns(dialog);});
        post(settings,WM_CLOSE);
        until("weather settings closed",[&]{return !find(nullptr,L"LumaTiles.Settings");});
        checkDock(panel);
        expect("city selection cancelled with no saved location",[](const State& s){
            return s.city.empty() && s.latitude==0 && s.longitude==0 && s.slots[3].visible;
        });
        expectWeatherIdle("city selection cancelled");
    }
    void chooseExampleCity() const {
        const auto settings=weatherSettings(chooseCityCommand);
        HWND dialog{},edit{};
        until("city editor", [&]{
            dialog=find(L"设置天气城市",L"#32770");
            if(dialog)edit=GetDlgItem(dialog,100);
            return owns(edit);
        });
        DWORD_PTR result{};
        require(SendMessageTimeoutW(edit,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"杭州"),
                                   SMTO_ABORTIFHUNG|SMTO_BLOCK,2000,&result) && result,"manual city input");
        auto ok=GetDlgItem(dialog,IDOK);
        require(owns(ok)&&IsWindowEnabled(ok),"confirm city");
        post(dialog,WM_COMMAND,MAKEWPARAM(IDOK,BN_CLICKED),reinterpret_cast<LPARAM>(ok));
        bool selected=false;
        until("pick first matching city", [&]{
            State s;
            if(widgets::loadState(dir,s)&&s.city==L"杭州"&&s.latitude>29&&s.latitude<31)return true;
            if(HWND menu=find(nullptr,L"#32768");menu && !selected){
                post(menu,WM_CHAR,L'1',1);selected=true;
            }
            return false;
        },25s);
        post(settings,WM_CLOSE);
        note("PASS manual city selection in settings and save");
    }
    void checkForecast() const {
        until("live weather presented",[&]{
            auto h=find(weatherName);return owns(h)&&GetPropW(h,L"WeatherReady");
        },25s);
        checkDock(dock());
        note("PASS real forecast presented without device location");
    }
    void submitTask(bool cancel, bool editing=false,bool capture=false,bool compact=false) const {
        auto tasks = find(tasksName);
        const int addX=compact?143:321;
        if (editing) {
            post(tasks, WM_COMMAND, focusCommand);
            post(tasks, WM_KEYDOWN, VK_DOWN); // Add button -> first task
            post(tasks, WM_KEYDOWN, VK_F2);
        } else {
            click(tasks, addX, 25);
        }
        HWND edit{};
        until("inline task editor appears", [&]{
            edit=GetDlgItem(tasks,100);
            return owns(edit)&&IsWindowVisible(edit)&&GetPropW(tasks,L"TaskEntryLength");
        });
        require(GetParent(edit)==tasks && !find(nullptr,L"#32770"),"unexpected task dialog");
        auto field=rect(edit),body=rect(tasks);
        require(field.left>body.left&&field.right<body.right&&field.top>body.top&&field.bottom<body.bottom,"editor outside card");
        require(SendMessageW(edit,EM_GETLIMITTEXT,0,0)==120,"task length limit");
        auto text = cancel ? L"取消后不应保存这一条" : editing ? updated : reminder;
        GUITHREADINFO info{sizeof(info)};
        require(GetGUIThreadInfo(GetWindowThreadProcessId(edit,nullptr),&info)&&info.hwndFocus==edit,
                "native input focus is inside the task card");
        if (editing) {
            DWORD_PTR result{};
            wchar_t content[121]{};
            require(SendMessageTimeoutW(edit, WM_GETTEXT, 121, reinterpret_cast<LPARAM>(content),
                                       SMTO_ABORTIFHUNG | SMTO_BLOCK, 2000, &result) &&
                    !wcscmp(content, reminder), "editor shows existing text");
        }
        for(const wchar_t* p=text;*p;++p)post(edit,WM_CHAR,*p,1);
        until("updated task text drawn", [&]{
            return size_t(GetPropW(tasks,L"TaskEntryLength"))==wcslen(text)+1;
        });
        require(HIWORD(SendMessageW(edit,EM_GETSEL,0,0))==wcslen(text),"caret follows typed characters");
        if(capture){
            until("expanded task field",[&]{return INT_PTR(GetPropW(tasks,L"DetailPhase"))==1000;});
            window_probe::capture(*this,tasks,dir/(compact?L"entry-1x1.png":L"entry.png"));
            click(tasks,addX,25);
        }else post(edit,WM_KEYDOWN,cancel?VK_ESCAPE:VK_RETURN);
        until("inline task editor closes", [&]{ return !owns(edit); });
        if(cancel&&!editing&&!capture){
            click(tasks,addX,25);
            until("task draft restored",[&]{
                edit=GetDlgItem(tasks,100);
                return owns(edit)&&IsWindowVisible(edit)&&
                       size_t(GetPropW(tasks,L"TaskEntryLength"))==wcslen(text)+1;
            });
            DWORD_PTR result{};
            wchar_t content[121]{};
            require(SendMessageTimeoutW(edit,WM_GETTEXT,121,reinterpret_cast<LPARAM>(content),
                                       SMTO_ABORTIFHUNG|SMTO_BLOCK,2000,&result)&&
                    !wcscmp(content,text),"Escape must preserve unsubmitted reminder");
            require(LOWORD(SendMessageW(edit,EM_GETSEL,0,0))==wcslen(text),"caret after restored draft");
            post(edit,WM_KEYDOWN,VK_ESCAPE);
            until("task draft collapsed", [&]{return !owns(edit);});
            note("PASS Escape collapses a new reminder, next plus restores its draft");
        }
        Sleep(100);
    }
    RECT drag(HWND w, bool cancel) const {
        auto start = rect(w);
        MONITORINFO mi{};
        mi.cbSize=sizeof mi;
        require(GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &mi) != FALSE,
                "monitor info");
        const int distance = MulDiv(80, start.bottom-start.top, widgets::side+2*widgets::margin);
        // Keep the destination on the same monitor even on left-aligned layouts.
        const int dx = start.left - mi.rcWork.left > distance ? -distance : distance;
        POINT point{(start.left + start.right)/2, (start.top + start.bottom)/2};
        auto local = [&](int step) {
            POINT p{point.x + MulDiv(dx, step, 8), point.y};
            require(ScreenToClient(w, &p) != FALSE, "drag mapping");
            return MAKELPARAM(p.x, p.y);
        };
        post(w, WM_MOUSEMOVE, 0, local(0));
        post(w, WM_LBUTTONDOWN, MK_LBUTTON, local(0));
        Sleep(60);
        for(int step=1;step<=8;++step) {
            post(w, WM_MOUSEMOVE, MK_LBUTTON, local(step));
            Sleep(50);
        }
        until("clock moves", [&]{ return std::abs(rect(w).left - start.left) >= distance/2; });
        if (cancel) {
            post(w, WM_CANCELMODE);
            until("drag rollback", [&]{
                const auto current = rect(w);
                return EqualRect(&current, &start);
            });
            post(w, WM_LBUTTONUP, 0, local(8)); // stale release must not toggle the clock
            note("PASS drag cancelled, previous clock position restored");
            return start;
        }
        post(w, WM_LBUTTONUP, 0, local(8));
        Sleep(300);
        auto end = rect(w);
        note("Clock moved horizontally " + std::to_string(end.left - start.left) + " px");
        return end;
    }
};

bool completed(const State& s) {
    return s.tasks.size() == 1 && s.tasks[0].text == updated && s.tasks[0].done;
}
void sizes(const fs::path& exe,const fs::path& dir,bool wide){
    using namespace std::chrono;
    SYSTEMTIME now{};GetLocalTime(&now);
    const int y=now.wYear,m=now.wMonth,d=now.wDay;
    const auto shown=year{y}/unsigned(m);
    State state;
    state.inkMode=2;
    state.doubleWidth={false,wide,wide,wide,true};
    state.tasks={{L"下载LumaTiles应用"}};
    state.dates={{y,m,d,L"初见纪念日"},{y,m,d==7?5:7,L"小满的生日"},{y,m,d==24?26:24,L"家庭日"}};
    std::sort(state.dates.begin(),state.dates.end(),[](const auto& a,const auto& b){return a.day<b.day;});
    dock::Config cfg;
    cfg.wallpaperMode=2;
    require(widgets::saveState(dir,state)&&dock::save(dir.wstring(),cfg),"seed width preview");
    Process child(dir);
    child.launch(exe,true);
    Sleep(440);
    const auto calendar=child.find(calendarName),tasks=child.find(tasksName),weather=child.find(weatherName);
    const std::array<HWND,widgets::cardCount> windows{child.find(clockName),calendar,tasks,weather,child.find(musicName)};
    std::array<RECT,widgets::cardCount> bodies{};
    for(int i=0;i<widgets::cardCount;++i){
        child.dimensions(windows[i],i,state);
        auto& r=bodies[i];
        r=child.rect(windows[i]);
        const auto pad=MulDiv(widgets::margin,r.bottom-r.top,widgets::side+2*widgets::margin);
        InflateRect(&r,-pad,-pad);
        const auto aspect=double(r.right-r.left)/(r.bottom-r.top);
        const bool expectWide=i==4||(i!=0&&wide);
        require(std::abs(aspect-(expectWide?double(widgets::wide)/widgets::side:1.))<.04,"actual card aspect ratio");
        for(int j=0;j<i;++j){
            RECT overlap{};
            require(!IntersectRect(&overlap,&r,&bodies[j]),"automatic widget placement overlaps");
        }
    }
    note(wide?"PASS three wide cards plus fixed clock/music":"PASS three square cards plus fixed clock/music");
    window_probe::capture(child,tasks,dir/(wide?L"tasks-1x2.png":L"tasks-1x1.png"));
    child.passiveWeather(wide);
    child.until("weather summary settled",[&]{return !GetPropW(weather,L"DetailPhase");});
    window_probe::capture(child,weather,dir/(wide?L"weather-1x2.png":L"weather-1x1.png"));
    child.click(weather,82,83);
    child.until("weather detail opened",[&]{
        return INT_PTR(GetPropW(weather,L"DetailPhase"))==1000&&GetPropW(weather,L"WeatherReady");
    });
    require(!child.find(L"设置天气城市",L"#32770"),"details must stay in the card");
    window_probe::capture(child,weather,dir/(wide?L"weather-detail-1x2.png":L"weather-detail-1x1.png"));
    child.click(weather,82,83);
    child.until("weather detail closed",[&]{return !GetPropW(weather,L"DetailPhase");});
    note("PASS in-place weather detail opens and returns to the forecast");
    window_probe::capture(child,calendar,dir/(wide?L"calendar-1x2.png":L"calendar-1x1.png"));
    // Derive today's actual grid cell from the local month, including six-week months.
    const int leading=int(weekday{sys_days{shown/1}}.iso_encoding())-1;
    const int weeks=(leading+int(unsigned((shown/last).day()))+6)/7;
    const int index=leading+d-1;
    const int x=widgets::px(84.f+(index%7-3)*20.3f);
    const int row=widgets::px(103.f+(index/7-(weeks-1)*.5f)*(weeks==6?16.65f:weeks==5?20.f:24.f));
    child.post(calendar,WM_MOUSEMOVE,0,child.at(calendar,x,row));
    child.until("hovered special date rendered",[&]{
        return INT_PTR(GetPropW(calendar,L"DateHover"))==d;
    });
    Sleep(340);
    window_probe::capture(child,calendar,dir/(wide?L"calendar-1x2-hover.png":L"calendar-1x1-hover.png"));
    child.post(calendar,WM_MOUSELEAVE);
    child.until("left special date",[&]{return !GetPropW(calendar,L"DateHover");});
    note("PASS calendar hover enters and leaves the marked current day");
    if(!wide){
        child.submitTask(false,false,true,true);
        auto correct=[&](const State& s){
            return s.dates==state.dates&&s.tasks.size()==2&&s.tasks[0].text==reminder&&
                   s.tasks[1].text==state.tasks[0].text&&!s.tasks[1].done;
        };
        child.expect("compact inline entry preserves calendar dates",correct);
        child.submitTask(true,false,false,true);
        child.expect("compact cancel leaves dates and tasks intact",correct);
        child.click(tasks,25,60);
        child.expect("compact task checked",[&](const State& s){return correct(s)&&s.tasks[0].done;});
        Sleep(760);
        child.click(tasks,25,60);
        child.expect("compact task unchecked",[&](const State& s){return correct(s)&&!s.tasks[0].done;});
    }
    child.close();
}
void run(const fs::path& exe, const fs::path& dir) {
    Process child(dir);
    child.launch(exe);
    child.expectWeatherIdle("first start without a city");
    const auto dock = child.dock();
    HWND clock=child.find(clockName),calendar=child.showAgenda(calendarName);
    State layout;
    layout.doubleWidth[1]=layout.doubleWidth[2]=true;
    child.dimensions(clock,0,layout);
    child.dimensions(calendar,1,layout);
    child.dimensions(child.find(weatherName),3,layout);
    child.dimensions(child.find(musicName),4,layout);
    child.exerciseMusic();
    child.exerciseWeather();
    child.click(clock,84,84);
    child.expect("digital clock", [&](const State& s){
        return s.stackOf(0)>=0&&s.stackOf(0)==s.stackOf(7)&&s.slot(7).visible&&s.digitalAt(7)&&
               child.find(digitalName)&&!child.find(clockName);
    });
    clock=child.find(digitalName);
    child.click(calendar, 143, 22);
    child.until("calendar next", [&]{ return reinterpret_cast<INT_PTR>(GetPropW(calendar,L"MonthOffset")) == 1; });
    child.click(calendar, 40, 22);
    child.until("calendar today", [&]{ return child.owns(calendar) && !GetPropW(calendar,L"MonthOffset"); });
    note("PASS calendar navigation and today");
    const HWND tasks=child.showAgenda(tasksName);
    child.dimensions(tasks,2,layout);
    child.submitTask(false);
    child.expect("Chinese task", [](const State& s){
        return s.tasks.size() == 1 && s.tasks[0].text == reminder && !s.tasks[0].done;
    });
    child.submitTask(true);
    child.submitTask(false, true);
    child.expect("cancelled extra task, edited first task via keyboard", [](const State& s){
        return s.tasks.size() == 1 && s.tasks[0].text == updated && !s.tasks[0].done;
    });
    child.click(tasks, 25, 58);
    child.expect("cancel add and toggle done", completed);
    BOOL animate=TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animate,0);
    auto verifyMotion=[&]{
        if(animate)child.until("particle motion started",[&]{return GetPropW(tasks,L"TaskEffect")!=nullptr;});
        child.until("particle motion settled",[&]{return !GetPropW(tasks,L"TaskEffect");});
    };
    verifyMotion();
    child.click(tasks,27,60);
    child.expect("undo completed task",[](const State& s){return s.tasks.size()==1&&!s.tasks[0].done;});
    verifyMotion();
    child.click(tasks,27,60);
    child.expect("complete again",completed);
    verifyMotion();
    note("PASS check and uncheck animation lifecycle");
    child.setGlass(clock, 1, "clock selects");
    child.setGlass(tasks, 2, "tasks select");
    calendar=child.showAgenda(calendarName);
    child.setGlass(calendar, 0, "calendar selects");
    child.setGlass(child.find(weatherName), 2, "weather selects");
    child.setGlass(child.find(musicName), 0, "music selects");
    child.setGlass(dock, 1, "Dock selects");
    child.setGlass(dock, 0, "Dock selects");
    child.setGlass(dock, 2, "Dock selects");
    // Leave both preferences non-default and different to catch conflation on restore.
    for (int mode : {1,2,0,1}) {
        child.post(clock, WM_COMMAND, WPARAM(300+mode));
        child.expect("ink mode switch", [mode](const State& s){ return s.inkMode == mode; });
        child.expectGlass(2, "ink change preserved");
    }
    child.post(dock, WM_COMMAND, 201);
    child.until("hide agenda", [&]{ return !child.find(calendarName)&&!child.find(tasksName); });
    child.checkDock(dock);
    require(child.clockPage()&&child.find(weatherName)&&child.find(musicName),"only agenda hidden");
    child.expect("Dock hides entire agenda", [](const State& s){return !s.slot(1).visible&&!s.slot(2).visible;});
    child.post(dock, WM_COMMAND, 201);
    child.until("show agenda", [&]{return child.find(calendarName)&&!child.find(tasksName);});
    child.expect("Dock restores agenda", [](const State& s){return s.slot(1).visible&&!s.slot(2).visible;});
    child.post(dock, WM_COMMAND, 204);
    child.until("hide all cards", [&]{ return !child.find(clockName) && !child.find(digitalName) && !child.find(calendarName)
                                               && !child.find(tasksName) && !child.find(weatherName)
                                               && !child.find(musicName); });
    child.checkDock(dock);
    child.post(dock, WM_COMMAND, 204);
    child.until("restore all cards", [&]{ return child.allCards(); });
    child.checkDock(dock);
    child.expectGlass(2, "reshown cards retained");
    child.expectWeatherIdle("all widgets hidden and restored");
    note("PASS Dock hides/restores all cards and remains visible and responsive");
    clock = child.find(digitalName);
    child.drag(clock, true);
    auto moved = child.drag(clock, false);
    auto before = child.expect("saved clock position", [](const State& s){
        return s.slot(0).placed&&s.slot(7).placed&&s.slot(7).visible&&s.digitalAt(7)&&completed(s);
    });
    child.checkDock(dock);
    child.close();
    child.launch(exe);
    child.expectGlass(2, "restart restored");
    child.expectWeatherIdle("restart without a city");
    auto after = Process::rect(child.find(digitalName));
    require(std::abs(moved.left-after.left) <= 2 && std::abs(moved.top-after.top) <= 2,
            "position across restart");
    child.expect("restart retained settings and tasks", [&](const State& s){
        return completed(s) && s.slots[0].x == before.slots[0].x &&
               s.slots[0].y == before.slots[0].y && s.slot(7).visible && s.digitalAt(7) && s.slots[1].visible &&
               s.slots[3].visible && s.city.empty() && s.latitude==0 && s.longitude==0 && s.inkMode == 1 &&
               s.slots[4].visible && !s.musicOnline;
    });
    child.click(child.find(digitalName), 84, 84);
    child.expect("live restored clock toggles back and retains task", [&](const State& s){
        return !s.digitalAt(0)&&s.slot(0).visible&&child.find(clockName)&&!child.find(digitalName)&&completed(s);
    });
    child.close();
    State longList;
    require(widgets::loadState(dir,longList),"read private task fixture");
    longList.tasks={{L"第一条"},{L"第二条"},{L"第三条"},{L"第四条"},{L"第五条"}};
    require(widgets::saveState(dir,longList),"save long task list");
    child.launch(exe,false,true);
    require(!child.find(nullptr,L"LumaTiles.Settings"),"login unexpectedly opened settings");
    auto list=child.showAgenda(tasksName);
    child.post(list,WM_MOUSEWHEEL,MAKEWPARAM(0,-WHEEL_DELTA));
    child.until("wheel inside a long list reveals item five",[&]{
        return INT_PTR(GetPropW(list,L"TaskFirstRow"))==2&&child.find(tasksName)==list;
    });
    child.click(list,86,140);
    HWND field{};
    child.until("clicking text opens the fifth item",[&]{
        field=GetDlgItem(list,100);
        if(!child.owns(field)||!IsWindowVisible(field))return false;
        wchar_t text[32]{};
        SendMessageW(field,WM_GETTEXT,std::size(text),LPARAM(text));
        return !wcscmp(text,L"第五条");
    });
    child.post(field,WM_CHAR,L'新',1);
    child.post(field,WM_KEYDOWN,VK_RETURN);
    child.expect("edit label without completing the task",[](const State& s){
        return s.tasks.size()==5&&s.tasks.back().text==L"新"&&!s.tasks.back().done;
    });
    child.post(list,WM_MOUSEWHEEL,MAKEWPARAM(MK_SHIFT,WHEEL_DELTA));
    child.until("shift wheel flips a long list to calendar",[&]{return child.find(calendarName)!=nullptr;});
    note("PASS quiet login, long-list scroll, edit task text and Shift+wheel");
    child.close();
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        bool live=argc==4 && std::wstring_view(argv[3])==L"--live";
        const bool green=argc==4&&std::wstring_view(argv[3])==L"--capture-green";
        bool capture=green||(argc==4&&std::wstring_view(argv[3])==L"--capture");
        const bool widths=argc==4&&std::wstring_view(argv[3])==L"--sizes";
        require(argc == 3 || live || capture || widths, "usage: widgets_probe.exe path/to/LumaTiles.exe new-test-directory [--live|--capture|--capture-green|--sizes]");
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        const auto exe = fs::absolute(argv[1]).lexically_normal();
        auto dir = fs::absolute(argv[2]).lexically_normal();
        if (dir.filename().empty()) dir = dir.parent_path();
        require(fs::is_regular_file(exe), "missing LumaTiles executable");
        require(fs::create_directories(dir), "refusing to reuse an existing test directory");
        logFile.open(dir / L"probe.log");
        require(logFile.good(), "cannot open probe.log");
        if(widths){
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
            sizes(exe,dir,true);
            sizes(exe,dir,false);
        }else if(capture){
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
            Process child(dir);
            State state;
            state.tasks={{L"取回冲洗好的照片"},{L"给阳台的薄荷浇水",true}};
            state.zoom=120;
            if(green)state.taskTint=1;
            dock::Config cfg;
            cfg.wallpaperMode=2;
            require(widgets::saveState(dir,state)&&dock::save(dir.wstring(),cfg),"seed preview");
            child.launch(exe,true);
            const auto tasks=child.find(tasksName);
            Sleep(500);
            window_probe::capture(child,child.find(weatherName),dir/L"weather.png");
            child.submitTask(false,false,true);
            child.expect("save inline via check button",[](const State& s){return s.tasks.size()==3&&s.tasks[0].text==reminder;});
            Sleep(420);
            window_probe::capture(child,tasks,dir/L"tasks.png");
            window_probe::recordTasks(child,tasks,dir/L"check.gif",[&]{child.click(tasks,27,60);});
            child.expect("check followed by undo",[](const State& s){return s.tasks.size()==3&&!s.tasks[0].done;});
            child.click(tasks,27,60);
            Sleep(820);
            window_probe::capture(child,tasks,dir/L"done.png");
            child.close();
        }else if(live){
            Process child(dir);
            child.launch(exe);
            child.expectWeatherIdle("before explicit city selection");
            child.chooseExampleCity();
            child.checkForecast();
            child.close();
            child.launch(exe);
            child.checkForecast();
            const auto settings=child.weatherSettings(clearCityCommand);
            child.expect("cleared city and saved coordinates",[](const State& s){
                return s.city.empty() && s.latitude==0 && s.longitude==0;
            });
            child.expectWeatherIdle("clear city without confirmation");
            child.post(settings,WM_CLOSE);
            child.close();
            child.launch(exe);
            child.expectWeatherIdle("restart after clearing city");
            child.close();
        }else run(exe, dir);
        note("PASS all widget integration checks");
        return 0;
    } catch (const winrt::hresult_error& e) {
        note("FAIL WGC "+std::to_string(e.code().value)+" "+winrt::to_string(e.message()));
        return 1;
    } catch (const std::exception& e) {
        note(std::string("FAIL ") + e.what());
        return 1;
    }
}

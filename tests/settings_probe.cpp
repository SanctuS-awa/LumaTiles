#include "../src/DockShell.h"
#include "../src/widgets/Storage.h"
#include <commctrl.h>
#include <shellapi.h>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>

// Exercise the shipping controls without injecting keyboard or pointer input.
// Only HWNDs belonging to the child that uses this private data directory qualify.
namespace {
namespace fs = std::filesystem;
constexpr auto settingsClass = L"LumaTiles.Settings";
constexpr auto dockClass = L"LumaDock.Window";
constexpr auto cardClass = L"LumaWidgets.Card";
constexpr int listId = 1100, up = 1101, down = 1102, unpin = 1103;
constexpr int wallpaperMode = 40;
constexpr int appearancePage = 1200, dockPage = 1201, pinsPage = 1202, widgetsPage = 1203;
constexpr int clockPreview = 1210, dockPreview = 1211;
constexpr int dockScale = 10, widgetScale = 400, hideDock = 1220;
constexpr int lightTheme = 1231, purple = 1241, back = 1250, forward = 1251, search = 1252;
constexpr int quit = 7, done = 1113;
constexpr auto task = L"保留这条提醒事项";
std::ofstream logFile;

void note(const std::string& text) {
    std::cout << text << std::endl;
    if (logFile.is_open()) logFile << text << std::endl;
}
void check(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

struct Child {
    HANDLE process{};
    DWORD pid{};
    Child(const fs::path& exe, const fs::path& dir, bool openSettings = true) {
        std::wstring command = L"\"" + exe.wstring() + L"\" \"--data-dir=" +
                               dir.wstring() + L"\" --test --defer-weather";
        if(openSettings)command += L" --settings";
        STARTUPINFOW si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        check(CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0,
                             nullptr, exe.parent_path().c_str(), &si, &pi) != FALSE, "start LumaTiles");
        CloseHandle(pi.hThread);
        process = pi.hProcess;
        pid = pi.dwProcessId;
    }
    Child(const Child&) = delete;
    Child& operator=(const Child&) = delete;
    ~Child() {
        if (auto host = dockWindow()) {
            PostMessageW(host, WM_CLOSE, 0, 0);
            WaitForSingleObject(process, 5000);
        }
        CloseHandle(process);
    }
    bool owns(HWND w) const {
        DWORD id{};
        return w && GetWindowThreadProcessId(w, &id) && pid == id &&
               WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    }
    HWND window(PCWSTR cls, PCWSTR title = nullptr, HWND after = nullptr, bool visibleOnly = true) const {
        while ((after = FindWindowExW(nullptr, after, cls, title)))
            if (owns(after) && (!visibleOnly || IsWindowVisible(after))) return after;
        return nullptr;
    }
    // The notification icon still dispatches to the same HWND when the Dock is hidden.
    HWND dockWindow() const { return window(dockClass, nullptr, nullptr, false); }
    void until(const char* what, auto condition) const {
        const auto deadline = GetTickCount64() + 12000;
        do {
            if (condition()) return;
            check(WaitForSingleObject(process, 30) == WAIT_TIMEOUT, "unexpected exit");
        } while (GetTickCount64() < deadline);
        throw std::runtime_error(std::string("timeout: ") + what);
    }
    void exited() const {
        DWORD status{};
        check(WaitForSingleObject(process, 8000) == WAIT_OBJECT_0 &&
              GetExitCodeProcess(process, &status) && status == 0, "expected clean exit");
    }
    LRESULT send(HWND w, UINT msg, WPARAM wp = 0, LPARAM lp = 0) const {
        DWORD_PTR result{};
        check(owns(w) && SendMessageTimeoutW(w, msg, wp, lp, SMTO_BLOCK | SMTO_ABORTIFHUNG,
                                             4000, &result), "send to test window");
        return LRESULT(result);
    }
    HWND visibleControl(int id) const {
        const HWND w = GetDlgItem(window(settingsClass), id);
        if (!owns(w) || !IsWindowVisible(w))
            throw std::runtime_error("missing or hidden control " + std::to_string(id));
        return w;
    }
    HWND control(int id) const {
        HWND w = visibleControl(id);
        if (!IsWindowEnabled(w)) throw std::runtime_error("disabled control " + std::to_string(id));
        return w;
    }
    void click(int id) const { send(control(id), BM_CLICK); }
    void key(int id, WPARAM vk) const {
        HWND w = control(id);
        const LPARAM bits = 1 | (LPARAM(MapVirtualKeyW(UINT(vk), MAPVK_VK_TO_VSC)) << 16) |
                            (vk == VK_RETURN ? 0 : 1 << 24);
        check(PostMessageW(w, WM_KEYDOWN, vk, bits) && PostMessageW(w, WM_KEYUP, vk, bits | 0xc0000000u),
              "post key to test control");
    }
    int position(int id) const { return int(send(control(id), TBM_GETPOS)); }
    void slider(int id, int low, int high, int expected) const {
        HWND w = control(id);
        wchar_t cls[64]{};
        check(GetClassNameW(w, cls, 64) && !_wcsicmp(cls, TRACKBAR_CLASSW), "native trackbar");
        check(send(w, TBM_GETRANGEMIN) == low && send(w, TBM_GETRANGEMAX) == high &&
              position(id) == expected, "slider range and position");
    }
    void setByKey(int id, WPARAM vk, int expected) const {
        key(id, vk);
        until("trackbar key updates position", [&] { return position(id) == expected; });
    }
    LPARAM previewPoint(HWND w, int xPercent, int yPercent) const {
        RECT r{};
        check(owns(w) && GetClientRect(w, &r) && !IsRectEmpty(&r), "preview client area");
        return MAKELPARAM(MulDiv(r.right, xPercent, 100), MulDiv(r.bottom, yPercent, 100));
    }
    void pressClock() const {
        HWND w = control(clockPreview);
        auto point = previewPoint(w, 58, 50);
        auto pressure = [&] {
            check(owns(w) && IsWindowVisible(w), "clock preview disappeared");
            return INT_PTR(GetPropW(w, L"GlassPressure"));
        };
        for (const auto finish : {WM_LBUTTONUP, WM_CANCELMODE, WM_LBUTTONUP}) {
            const auto start = GetTickCount64();
            send(w, WM_LBUTTONDOWN, MK_LBUTTON, point);
            Sleep(400);
            const auto held = pressure();
            note("hit right="+std::to_string(INT_PTR(GetPropW(w,L"PreviewHit")))+
                " pointer="+std::to_string(LOWORD(point))+
                " capture="+std::to_string(INT_PTR(GetPropW(w,L"PreviewGrab"))));
            send(w, finish, 0, point);
            const auto release = GetTickCount64();
            Sleep(400);
            const auto released = pressure();
            note("Clock preview pressure held=" + std::to_string(held) +
                 " released=" + std::to_string(released) +
                 " finish=" + (finish == WM_CANCELMODE ? "cancel" : "up") +
                 " held_ms=" + std::to_string(release-start) +
                 " released_ms=" + std::to_string(GetTickCount64()-release));
            check(held > 90 && released == 0, "off-center clock press and release");
        }
        note("PASS glass clock responds to repeated off-center presses and settles after release and cancellation");
    }
    void dragDock(bool cancel) const {
        HWND w = control(dockPreview);
        send(w, WM_LBUTTONDOWN, MK_LBUTTON, previewPoint(w, 50, 78));
        for (int y = 70; y >= 22; y -= 8) {
            Sleep(20);
            send(w, WM_MOUSEMOVE, MK_LBUTTON, previewPoint(w, 50, y));
        }
        if (cancel) send(w, WM_CANCELMODE);
        else send(w, WM_LBUTTONUP, 0, previewPoint(w, 50, 22));
    }
    int clickScale() const {
        HWND w = control(dockScale);
        // Stay between legacy presets, which use the old size field on disk.
        auto point = previewPoint(w, 25, 50);
        send(w, WM_LBUTTONDOWN, MK_LBUTTON, point);
        send(w, WM_LBUTTONUP, 0, point);
        int result = position(dockScale);
        check(result > 70 && result < 100, "track click should shrink icons");
        return result;
    }
    int dragScale(bool cancel) const {
        HWND w = control(dockScale);
        const int before = position(dockScale);
        send(w, WM_LBUTTONDOWN, MK_LBUTTON, previewPoint(w, 25, 50));
        for (int x = 30; x <= 80; x += 10) {
            Sleep(20);
            send(w, WM_MOUSEMOVE, MK_LBUTTON, previewPoint(w, x, 50));
        }
        const int live = position(dockScale);
        if (cancel) send(w, WM_CANCELMODE);
        else send(w, WM_LBUTTONUP, 0, previewPoint(w, 80, 50));
        const int result = position(dockScale);
        check(live > 100 && live < 140, "trackbar live drag");
        check(result == (cancel ? before : live), "trackbar drag cancel or commit");
        return result;
    }
    void verifyMode(int expected) const {
        for (int i = 0; i < 3; ++i)
            check(send(control(wallpaperMode + i), BM_GETCHECK) ==
                  (i == expected ? BST_CHECKED : BST_UNCHECKED), "wallpaper mode selection");
    }
    void verifyColors() const {
        for (int id = 1230; id <= 1232; ++id)
            check(send(control(id), BM_GETCHECK) == (id == lightTheme ? BST_CHECKED : BST_UNCHECKED),
                  "light theme selection");
        for (int id = 1240; id <= 1247; ++id)
            check(send(control(id), BM_GETCHECK) == (id == purple ? BST_CHECKED : BST_UNCHECKED),
                  "purple accent selection");
    }
    void select(std::initializer_list<int> rows) const {
        HWND list = control(listId);
        check(send(list, LB_SETSEL, FALSE, -1) != LB_ERR, "clear selection");
        for (int i : rows) check(send(list, LB_SETSEL, TRUE, i) != LB_ERR, "select row");
        check(send(list, LB_GETSELCOUNT) == LRESULT(rows.size()), "multi-selection");
        send(window(settingsClass), WM_COMMAND, MAKEWPARAM(listId, LBN_SELCHANGE), LPARAM(list));
    }
    void ready() const {
        until("single settings window, Dock and page navigation", [&] {
            HWND settings = window(settingsClass);
            if (!settings || !dockWindow() || window(settingsClass, nullptr, settings)) return false;
            HWND nav = GetDlgItem(settings, appearancePage);
            return owns(nav) && IsWindowVisible(nav);
        });
    }
    void verifyPage(int active) const {
        HWND panel = window(settingsClass);
        for (int id : {appearancePage, dockPage, pinsPage, widgetsPage, quit, done, search}) control(id);
        for (int id : {back, forward}) visibleControl(id);
        auto verify = [&](int page, std::initializer_list<int> ids) {
            for (int id : ids) {
                HWND w = GetDlgItem(panel, id);
                if (!owns(w) || (IsWindowVisible(w) != FALSE) != (page == active))
                    throw std::runtime_error("wrong visibility for control " + std::to_string(id) +
                                             " on page " + std::to_string(active));
            }
        };
        verify(appearancePage, {8, 20, 21, 22, 40, 41, 42, clockPreview,
                                1230, lightTheme, 1232, 1240, purple, 1242, 1243, 1244, 1245, 1246, 1247});
        verify(dockPage, {5, dockScale, 30, 31, 32, dockPreview, hideDock});
        verify(pinsPage, {3, 4, listId, up, down, unpin});
        verify(widgetsPage, {95, 200, 201, 202, 203, 204, 205, 206, 208, 209, 212,
                             300, 301, 302, widgetScale, 1110, 1111, 1112});
        // The isolated fixture never selects a city or starts forecast requests.
        for (int id : {210, 211}) {
            HWND w = GetDlgItem(panel, id);
            check(owns(w) && !IsWindowVisible(w), "clear and refresh must be hidden without a city");
        }
    }
    void searchAndHistory() const {
        HWND edit = control(search);
        wchar_t cls[64]{};
        check(GetClassNameW(edit, cls, 64) && !_wcsicmp(cls, L"EDIT"), "native search field");
        check(send(edit, WM_SETTEXT, 0, LPARAM(L"隐藏")) != 0, "type search query");
        check(IsWindowVisible(GetDlgItem(window(settingsClass), dockPage)) &&
              !IsWindowVisible(GetDlgItem(window(settingsClass), appearancePage)), "filter navigation");
        key(search, VK_RETURN);
        until("search opens Dock settings", [&] {
            return IsWindowVisible(GetDlgItem(window(settingsClass), hideDock));
        });
        send(window(settingsClass), WM_NULL);
        check(send(edit, WM_GETTEXTLENGTH) == 0, "clear search on navigation");
        verifyPage(dockPage);
        click(back);
        verifyPage(appearancePage);
        click(forward);
        verifyPage(dockPage);
        note("PASS search for hide in Chinese, Enter, Back and Forward");
    }
    void navigate(int page, bool enter = false) const {
        if (enter) {
            // Deliver Enter only to the test button; never inject global modifiers.
            HWND button = control(page);
            check(PostMessageW(button, WM_KEYDOWN, VK_RETURN, 1) != FALSE, "Enter on navigation button");
            constexpr int markers[] = {20, 10, listId, 200};
            until("Enter switches page", [&] {
                return IsWindowVisible(GetDlgItem(window(settingsClass), markers[page - appearancePage]));
            });
            send(window(settingsClass), WM_NULL);
        } else click(page);
        verifyPage(page);
    }
    void pins(int rows) const {
        navigate(pinsPage);
        until("visible pins list with expected row count", [&] {
            return send(control(listId), LB_GETCOUNT) == rows;
        });
    }
    void closeSettings() const {
        send(window(settingsClass), WM_CLOSE);
        until("close settings only", [&] { return !window(settingsClass); });
        send(dockWindow(), WM_NULL);
    }
    void openFromTray() const {
        send(dockWindow(), WM_APP + 10, 0, MAKELPARAM(NIN_SELECT, 1));
        ready();
    }
    void verifyVisibility(bool hidden) const {
        check(send(control(hideDock), BM_GETCHECK) == (hidden ? BST_CHECKED : BST_UNCHECKED),
              "Dock hidden switch");
        check(!GetDlgItem(window(settingsClass), 1221),"unexpected second visibility switch");
        check((IsWindowEnabled(visibleControl(dockPreview)) != FALSE) == !hidden &&
              (IsWindowVisible(GetDlgItem(window(settingsClass),9)) != FALSE) == !hidden,
              "preview and reveal availability");
    }
};

void exercise(const fs::path& exe, const fs::path& dir) {
    wchar_t system[MAX_PATH]{};
    UINT n = GetSystemDirectoryW(system, MAX_PATH);
    check(n && n < MAX_PATH, "system directory");
    // These are real icon sources only. No application is launched by the test Dock.
    dock::Config seed;
    seed.x = .25;
    seed.y = .75;
    seed.paths = {exe.wstring(), (fs::path(system) / L"notepad.exe").wstring(),
                  (fs::path(system) / L"calc.exe").wstring(), (fs::path(system) / L"cmd.exe").wstring()};
    widgets::State initial;
    initial.tasks.push_back({task, true});
    check(dock::save(dir.wstring(), seed) && widgets::saveState(dir, initial), "seed private settings");
    Child app(exe, dir);
    app.ready();
    app.verifyPage(appearancePage);
    HWND original = app.window(settingsClass);
    Child(exe, dir).exited();
    app.ready();
    check(app.window(settingsClass) == original, "second --settings reused open window");
    app.closeSettings();
    Child(exe, dir).exited();
    app.ready();
    app.closeSettings();
    app.openFromTray();
    note("PASS singleton, close settings without quitting, reopen via --settings and tray click");
    check(PostMessageW(app.window(settingsClass),WM_KEYDOWN,VK_ESCAPE,0)!=FALSE,"send Escape");
    app.until("Escape closes settings",[&]{return !app.window(settingsClass);});
    app.send(app.dockWindow(),WM_COMMAND,100);
    app.ready();
    app.click(done);
    app.until("Done closes settings",[&]{return !app.window(settingsClass);});
    app.send(app.dockWindow(),WM_COMMAND,100);
    app.ready();
    note("PASS Escape and Done close only the settings window");
    for (int page : {dockPage, pinsPage, widgetsPage, appearancePage}) app.navigate(page, true);
    note("PASS Enter on each navigation button, page visibility and persistent actions");

    auto expectDock = [&](const char* what, auto valid) {
        app.until(what, [&] {
            dock::Config c;
            return dock::load(dir.wstring(), c) && valid(c);
        });
        note(std::string("PASS ") + what);
    };
    app.verifyMode(0);
    for (int mode : {1, 0, 2}) {
        app.click(wallpaperMode + mode);
        app.verifyMode(mode);
        expectDock("selected wallpaper mode persisted", [&](const auto& c) {
            return c.wallpaperMode == mode && c.paths == seed.paths;
        });
    }
    app.click(22);
    app.click(lightTheme);
    app.click(purple);
    app.verifyColors();
    expectDock("light theme and purple accent saved", [](const dock::Config& c) {
        return c.theme == 1 && c.accent == 1;
    });
    app.verifyPage(appearancePage);
    app.pressClock();
    app.searchAndHistory();
    app.slider(dockScale, 70, 140, 100);
    app.click(5);
    auto standardBottom = [](const dock::Config& c) {
        return (c.iconScale == 100 || (!c.iconScale && c.size == 1)) && c.x == .5 && c.y == 1;
    };
    expectDock("Dock preview starts at bottom center, standard size", standardBottom);
    Sleep(150);
    app.dragDock(true);
    Sleep(150);
    dock::Config cancelled;
    check(app.send(app.control(5), BM_GETCHECK) == BST_CHECKED &&
          dock::load(dir.wstring(), cancelled) && standardBottom(cancelled) &&
          cancelled.paths == seed.paths, "cancelled preview drag changed position or pins");
    note("PASS cancelling Dock preview drag kept bottom center and pin order");
    app.dragDock(false);
    expectDock("Dock preview drag saved top center", [&](const dock::Config& c) {
        return app.position(dockScale) == 100 && c.x == .5 && c.y == 0 && c.paths == seed.paths;
    });
    check(app.send(app.control(30), BM_GETCHECK) == BST_CHECKED, "preview drag selects top placement");
    const int clicked = app.clickScale();
    expectDock("track click persisted", [&](const auto& c) { return c.iconScale == clicked; });
    check(app.dragScale(true) == clicked, "cancel restores last committed icon scale");
    Sleep(150);
    check(dock::load(dir.wstring(), cancelled) && cancelled.iconScale == clicked,
          "cancelled scale leaked into settings");
    const int dragged = app.dragScale(false);
    expectDock("track drag committed after cancellation", [&](const auto& c) { return c.iconScale == dragged; });
    app.setByKey(dockScale, VK_HOME, 70);
    app.key(dockScale, VK_RIGHT);
    app.until("Right increases icon scale", [&] { return app.position(dockScale) > 70; });
    app.setByKey(dockScale, VK_LEFT, 70);
    app.setByKey(dockScale, VK_END, 140);
    note("PASS Dock trackbar click, drag, cancellation, Home, Right, Left and End");
    app.click(5);
    auto appearance = [](const dock::Config& c) {
        return c.theme == 1 && c.accent == 1 && !c.hidden &&
               c.wallpaperMode == 2 && c.material == 2 && c.iconScale == 140 &&
               c.x == .5 && c.y == 1 && c.monitor.empty();
    };
    expectDock("material, 140 percent icon scale and bottom-center placement", appearance);
    app.pins(4);
    auto paths = seed.paths;
    app.select({0,2});
    app.navigate(widgetsPage);
    app.pins(4);
    check(app.send(app.control(listId), LB_GETSELCOUNT) == 2 &&
          app.send(app.control(listId), LB_GETSEL, 0) == 1 &&
          app.send(app.control(listId), LB_GETSEL, 2) == 1, "multi-selection lost across pages");
    note("PASS nonadjacent pin selection retained across page switches");
    app.click(down);
    std::swap(paths[0],paths[1]);
    std::swap(paths[2],paths[3]);
    expectDock("move two nonadjacent rows down", [&](const auto& c){return c.paths==paths;});
    app.click(up);
    paths=seed.paths;
    expectDock("move same selection back up", [&](const auto& c){return c.paths==paths;});
    app.select({2});
    app.click(up);
    std::swap(paths[1], paths[2]);
    expectDock("move up", [&](const auto& c) { return c.paths == paths; });
    app.select({2});
    app.click(down);
    std::swap(paths[2], paths[3]);
    expectDock("move down", [&](const auto& c) { return c.paths == paths; });
    app.select({0, 2});
    app.click(unpin);
    paths = {seed.paths[2], seed.paths[1]};
    expectDock("unpin two nonadjacent rows, preserve order and preferences",
               [&](const auto& c) { return c.paths == paths && appearance(c); });
    app.pins(2);
    check(fs::is_regular_file(exe) && fs::is_regular_file(seed.paths[3]), "pins leave files intact");

    auto visible = [&](const Child& child, unsigned mask) {
        constexpr PCWSTR names[] = {L"LumaWidgets.Clock", L"LumaWidgets.Calendar",
                                    L"LumaWidgets.Tasks", L"LumaWidgets.Weather"};
        widgets::State state;
        if (!widgets::loadState(dir, state)) return false;
        for (int i = 0; i < widgets::cardCount; ++i) {
            bool expected = (mask & (1u << i)) != 0;
            if (state.slots[i].visible != expected ||
                (child.window(cardClass, names[i]) != nullptr) != expected) return false;
        }
        return true;
    };
    app.navigate(dockPage);
    const HWND host = app.dockWindow();
    auto expectVisibility = [&](bool hidden) {
        app.until("saved visibility, actual Dock and four independent widgets", [&] {
            dock::Config c;
            return app.owns(host) && app.dockWindow() == host && (IsWindowVisible(host) != FALSE) == !hidden &&
                   dock::load(dir.wstring(), c) && c.hidden == hidden && visible(app, 15);
        });
        app.verifyVisibility(hidden);
    };
    expectVisibility(false);
    app.click(hideDock);
    expectVisibility(true);
    app.closeSettings();
    check(!IsWindowVisible(host) && app.owns(host), "hidden host retained after closing panel");
    Child(exe, dir, false).exited();
    app.ready();
    app.verifyPage(dockPage);
    expectVisibility(true);
    note("PASS second launch without --settings opened restoration controls without revealing Dock");
    app.closeSettings();
    app.openFromTray();
    app.verifyPage(dockPage);
    expectVisibility(true);
    app.click(hideDock);
    expectVisibility(false);
    note("PASS hidden Dock restored through tray, all four cards retained");
    app.navigate(widgetsPage);
    app.click(204);
    app.until("hide all", [&] { return visible(app, 0); });
    app.click(204);
    app.until("show all", [&] { return visible(app, 15); });
    app.click(208);
    app.until("hide weather", [&] { return visible(app, 7); });
    app.click(201);
    app.until("hide calendar", [&] { return visible(app, 5); });
    note("PASS group and individual widget visibility, disk and actual windows agree");
    app.click(1111);
    app.click(206);
    app.click(301);
    app.slider(widgetScale, 75, 130, 100);
    app.setByKey(widgetScale, VK_END, 130);
    app.until("130 percent widget scale persisted", [&] {
        widgets::State s;
        return widgets::loadState(dir, s) && s.zoom == 130;
    });
    app.setByKey(widgetScale, VK_HOME, 75);
    auto preferences = [&](bool digital) {
        widgets::State s;
        return widgets::loadState(dir, s) && s.locked && s.digital == digital && s.zoom == 75 &&
               s.inkMode == 1 && s.city.empty() && s.tasks.size() == 1 &&
               s.tasks[0].text == task && s.tasks[0].done;
    };
    app.until("widget preferences", [&] { return preferences(true); });
    note("PASS clock mode, lock, ink, 75 to 130 percent widget scale and retained task");
    app.navigate(appearancePage);
    app.verifyMode(2);
    check(app.send(app.control(22), BM_GETCHECK) == BST_CHECKED, "material selection across pages");
    app.navigate(dockPage);
    app.slider(dockScale, 70, 140, 140);
    check(app.send(app.control(5), BM_GETCHECK) == BST_CHECKED, "placement across pages");
    note("PASS page navigation via BM_CLICK and retained appearance and Dock selections");
    app.send(app.dockWindow(), WM_CLOSE);
    app.exited();

    Child restarted(exe, dir);
    restarted.ready();
    restarted.verifyPage(appearancePage);
    restarted.verifyMode(2);
    restarted.verifyColors();
    dock::Config restored;
    check(dock::load(dir.wstring(), restored) && appearance(restored), "appearance on restart");
    restarted.navigate(dockPage);
    restarted.slider(dockScale, 70, 140, 140);
    restarted.verifyVisibility(false);
    note("PASS restored static wallpaper, theme, accent, visibility and icon scale");
    restarted.until("visibility after restart", [&] { return visible(restarted, 5); });
    // Force a fresh write from both live models to verify they actually read the files.
    restarted.navigate(widgetsPage);
    restarted.slider(widgetScale, 75, 130, 75);
    restarted.click(1110);
    restarted.until("retained widget settings", [&] { return preferences(false); });
    restarted.pins(2);
    restarted.select({0});
    restarted.click(down);
    std::swap(paths[0], paths[1]);
    restarted.until("retained Dock settings and pin order", [&] {
        dock::Config c;
        return dock::load(dir.wstring(), c) && c.paths == paths && appearance(c);
    });
    restarted.send(restarted.dockWindow(), WM_CLOSE);
    restarted.exited();
    note("PASS restart retained both configurations and order, clean shutdown");
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        check(argc == 3, "usage: settings_probe.exe path/to/LumaTiles.exe new-directory");
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        const auto exe = fs::absolute(argv[1]).lexically_normal();
        auto dir = fs::absolute(argv[2]).lexically_normal();
        if (dir.filename().empty()) dir = dir.parent_path();
        check(fs::is_regular_file(exe), "missing executable");
        check(fs::create_directories(dir), "refusing to reuse an existing test directory");
        logFile.open(dir / L"settings-probe.log");
        check(logFile.good(), "open probe log");
        exercise(exe, dir);
        return 0;
    } catch (const std::exception& e) {
        note(std::string("FAIL ") + e.what());
        return 1;
    }
}

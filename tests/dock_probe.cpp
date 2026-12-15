// Run explicitly with LumaTiles.exe and a new, empty evidence directory.
// --reveal and --hidden move the pointer. --tap clicks the isolated test shortcut once.
#include "DockShell.h"
#include "DockLayout.h"
#include "widgets/Widgets.h"
#include "Edge.h"
#include <shellapi.h>
#include <oleacc.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;
using Pins = std::vector<std::wstring>;

void require(bool ok, const char* step) {
    if (!ok) throw std::runtime_error(step);
}

template<class Predicate>
bool waitFor(Predicate ready, DWORD milliseconds) {
    const auto deadline = GetTickCount64() + milliseconds;
    for (;;) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (ready()) return true;
        if (GetTickCount64() >= deadline) return false;
        MsgWaitForMultipleObjectsEx(0, nullptr, 15, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    }
}
void settle(DWORD ms = 350) { waitFor([] { return false; }, ms); }

// Only the link is clicked. The other two are genuine EXE pins.
Pins makePins(const fs::path& folder, const fs::path& receipt) {
    wchar_t self[32768]{}, system[MAX_PATH]{};
    const DWORD count = GetModuleFileNameW(nullptr, self, ARRAYSIZE(self));
    require(count && count < ARRAYSIZE(self) && GetSystemDirectoryW(system, MAX_PATH), "paths");
    const auto shortcut = folder / L"启动测试.lnk";
    const auto arguments = L"--launched \"" + receipt.wstring() + L"\"";
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> file;
    require(SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&link))) &&
            SUCCEEDED(link->SetPath(self)) && SUCCEEDED(link->SetArguments(arguments.c_str())) &&
            SUCCEEDED(link.As(&file)) && SUCCEEDED(file->Save(shortcut.c_str(), TRUE)), "shortcut");
    const auto calc = fs::path(system) / L"calc.exe";
    const auto notes = fs::path(system) / L"notepad.exe";
    require(fs::exists(calc) && fs::exists(notes), "system applications");
    require(std::ofstream(receipt, std::ios::binary).good(), "new receipt");
    return {shortcut.wstring(), calc.wstring(), notes.wstring()};
}

// Append one record per process, even when two launches overlap.
int launched(const fs::path& receipt) {
    if (receipt.filename() != L"launches.bin" || !receipt.is_absolute()) return 2;
    const HANDLE out = CreateFileW(receipt.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ |
        FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) return 1;
    const DWORD pid = GetCurrentProcessId();
    DWORD written{};
    const bool success = WriteFile(out, &pid, sizeof pid, &written, nullptr) && written == sizeof pid;
    CloseHandle(out);
    return success ? 0 : 1;
}

bool saved(const fs::path& folder, const Pins& pins) {
    dock::Config c;
    return dock::load(folder.wstring(), c) &&
        std::equal(c.paths.begin(), c.paths.end(), pins.begin(), pins.end(),
            [](auto& a, auto& b) { return !_wcsicmp(a.c_str(), b.c_str()); });
}

struct Child {
    HANDLE process{};
    DWORD pid{};
    HWND window{};

    bool own(HWND candidate) const {
        DWORD owner{};
        return candidate && GetWindowThreadProcessId(candidate, &owner) && owner == pid &&
               WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    }
    void start(const fs::path& program, const fs::path& folder, std::ofstream& log,
               bool expectHidden = false) {
        auto cmd = L"\"" + program.wstring() + L"\" --data-dir=\"" + folder.wstring() + L"\"";
        STARTUPINFOW si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        require(CreateProcessW(program.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                               folder.c_str(), &si, &pi) != FALSE, "CreateProcess");
        CloseHandle(pi.hThread);
        process = pi.hProcess;
        pid = pi.dwProcessId;
        log << "child_pid=" << pid << '\n';
        require(waitFor([&] {
            require(WaitForSingleObject(process, 0) == WAIT_TIMEOUT, "early exit");
            HWND w{};
            while ((w = FindWindowExW(nullptr, w, L"LumaDock.Window", nullptr)) != nullptr) {
                if (!own(w)) continue;
                window = w;
                return expectHidden || IsWindowVisible(w) != FALSE;
            }
            return false;
        }, 12000), "child window");
        if (expectHidden)
            require(WaitForInputIdle(process, 10000) == 0, "hidden child initialization");
        send(WM_NULL);
        if (expectHidden)
            require(!waitFor([&] { return !own(window) || IsWindowVisible(window); }, 500),
                    "expected hidden startup");
        else settle();
        RECT r{};
        require(GetWindowRect(window, &r) != FALSE, "child geometry");
        log << "dpi=" << GetDpiForWindow(window) << " window=" << r.left << ',' << r.top
            << ',' << r.right << ',' << r.bottom << '\n';
    }
    bool close() {
        if (!process) return true;
        if (own(window)) PostMessageW(window, WM_CLOSE, 0, 0);
        DWORD code{};
        const bool done = WaitForSingleObject(process, 5000) == WAIT_OBJECT_0 &&
                          GetExitCodeProcess(process, &code) && code == 0;
        CloseHandle(process);
        process = nullptr;
        return done;
    }
    ~Child() { close(); }
    HWND popup(const wchar_t* cls, const wchar_t* title = nullptr) const {
        HWND w{};
        while ((w = FindWindowExW(nullptr, w, cls, title)) != nullptr)
            if (own(w) && IsWindowVisible(w)) return w;
        return nullptr;
    }
    void post(HWND target, UINT msg, WPARAM wp = 0, LPARAM lp = 0) const {
        require(own(target) && PostMessageW(target, msg, wp, lp), "child post");
    }
    void send(UINT msg, WPARAM wp = 0, LPARAM lp = 0) const {
        DWORD_PTR result{};
        require(own(window) && SendMessageTimeoutW(window, msg, wp, lp, SMTO_ABORTIFHUNG |
            SMTO_ERRORONEXIT, 5000, &result), "child message");
    }
    POINT slot(int index) const {
        RECT r{};
        require(GetClientRect(window, &r) != FALSE, "client");
        const int pitch = MulDiv(56, GetDpiForWindow(window), 96);
        const int shift = MulDiv(dock::settingsWidth/2, GetDpiForWindow(window), 96);
        return {r.right/2 - shift + (index-1)*pitch, r.bottom/2};
    }
    void drop(const Pins& pins) const {
        std::wstring paths;
        for (const auto& path : pins) { paths += path; paths += L'\0'; }
        const size_t bytes = (paths.size()+1) * sizeof(wchar_t);
        HGLOBAL data = GlobalAlloc(GHND | GMEM_SHARE, sizeof(DROPFILES) + bytes);
        require(data != nullptr, "drop allocation");
        auto* packet = static_cast<DROPFILES*>(GlobalLock(data));
        if (!packet) { GlobalFree(data); throw std::runtime_error("drop lock"); }
        packet->pFiles = sizeof(DROPFILES);
        packet->pt = slot(1);
        packet->fWide = TRUE;
        std::memcpy(packet+1, paths.c_str(), bytes);
        GlobalUnlock(data);
        // The receiver owns the posted HDROP and calls DragFinish.
        if (!own(window) || !PostMessageW(window, WM_DROPFILES, WPARAM(data), 0)) {
            GlobalFree(data);
            throw std::runtime_error("WM_DROPFILES");
        }
    }
    void mouse(UINT message, POINT p, bool down) const {
        send(message, down ? MK_LBUTTON : 0, MAKELPARAM(p.x, p.y));
    }
    void click(int index, const fs::path& receipt, unsigned expected) const {
        const POINT p = slot(index);
        mouse(WM_MOUSEMOVE, p, false);
        mouse(WM_LBUTTONDOWN, p, true);
        settle(65);
        mouse(WM_LBUTTONUP, p, false);
        const size_t bytes = expected * sizeof(DWORD);
        require(waitFor([&]{ return fs::file_size(receipt) >= bytes; }, 5000), "launch missing");
        settle(500);
        require(fs::file_size(receipt) == bytes, "duplicate launch");
    }
    void drag(bool cancel, bool outside) const {
        const POINT from = slot(0), to = slot(2);
        mouse(WM_LBUTTONDOWN, from, true);
        for (int i = 1; i <= 8; ++i) {
            mouse(WM_MOUSEMOVE, {from.x + (to.x-from.x)*i/8,
                outside ? from.y - from.y*i/2 : from.y}, true);
            settle(20);
        }
        if (cancel) send(WM_CANCELMODE);
        mouse(WM_LBUTTONUP, {to.x, outside ? -3*from.y : to.y}, false);
        settle();
    }
};

// The file entry is a visible edit hosted in a combo box. Ignore the dialog's
// search field, address bar and all controls outside this child process.
struct PickerControls {
    const Child& app;
    HWND filename{}, ok{};
    static BOOL CALLBACK inspect(HWND w, LPARAM data) {
        auto& controls = *reinterpret_cast<PickerControls*>(data);
        if (!controls.app.own(w) || !IsWindowVisible(w)) return TRUE;
        wchar_t cls[64]{}, parent[64]{};
        GetClassNameW(w, cls, ARRAYSIZE(cls));
        if (!_wcsicmp(cls, L"Button") && GetDlgCtrlID(w) == IDOK) controls.ok = w;
        if (_wcsicmp(cls, L"Edit") || !IsWindowEnabled(w)) return TRUE;
        HWND container = GetParent(w);
        GetClassNameW(container, parent, ARRAYSIZE(parent));
        if (!_wcsicmp(parent, L"ComboBox") &&
            (GetDlgCtrlID(container) == 1148 || GetDlgCtrlID(w) == 1001))
            controls.filename = w;
        return TRUE;
    }
};

void testPicker(const Child& app, const fs::path& folder, const std::wstring& path, std::ofstream& log) {
    const auto width = [&] {
        RECT r{};
        require(app.own(app.window) && GetClientRect(app.window, &r), "picker dock width");
        return r.right;
    };
    const auto emptyWidth = width();
    const auto centre = app.slot(1);
    HWND picker{}, menu{};
    try {
        // Both operations open nested message loops. Post their release and
        // inspect the resulting owned window before sending the next action.
        app.mouse(WM_LBUTTONDOWN, centre, true);
        app.post(app.window, WM_LBUTTONUP, 0, MAKELPARAM(centre.x, centre.y));
        require(waitFor([&] { return (picker = app.popup(L"#32770", L"添加应用")) != nullptr; },
            7000), "file picker");
        log << "picker_visible=1\n";
        PickerControls controls{app};
        require(waitFor([&] {
            EnumChildWindows(picker, PickerControls::inspect, LPARAM(&controls));
            return app.own(controls.filename) && app.own(controls.ok);
        }, 4000), "file picker controls");
        settle(250);
        const HWND edit = controls.filename;
        DWORD_PTR result{};
        require(app.own(edit) && IsChild(picker, edit) && SendMessageTimeoutW(edit, WM_SETTEXT, 0,
            LPARAM(path.c_str()), SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, 2000, &result) && result,
            "file picker path");
        wchar_t entered[MAX_PATH]{};
        require(app.own(edit) && SendMessageTimeoutW(edit, WM_GETTEXT, ARRAYSIZE(entered),
            LPARAM(entered), SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, 2000, &result) &&
            !_wcsicmp(path.c_str(), entered), "file picker readback");
        require(waitFor([&] { return IsWindowEnabled(controls.ok) != FALSE; }, 1500),
            "file picker OK");
        app.post(controls.ok, BM_CLICK);
        if (!waitFor([&] { return !IsWindowVisible(picker); }, 1500) && app.own(controls.ok) &&
            IsWindowEnabled(picker)) {
            // BM_CLICK can be ignored by an inactive common dialog.
            app.post(picker, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), LPARAM(controls.ok));
        }
        require(waitFor([&] {
            return !IsWindowVisible(picker) && saved(folder, {path}) && width() < emptyWidth;
        }, 5000), "selected EXE persisted");
        log << "picker_saved=notepad.exe\n";
        settle();
        const auto icon = app.slot(1);
        app.post(app.window, WM_RBUTTONUP, 0, MAKELPARAM(icon.x, icon.y));
        require(waitFor([&] { return (menu = app.popup(L"#32768")) != nullptr; }, 3000),
            "item context menu");
        log << "item_menu=1\n";
        // Dispatch the native menu's R mnemonic exclusively to its own queue.
        app.post(menu, WM_CHAR, L'R', 1);
        if (!waitFor([&] { return !IsWindowVisible(menu); }, 800) && app.own(menu))
            app.post(app.window, WM_CHAR, L'r', 1);
        require(waitFor([&] {
            return !IsWindowVisible(menu) && saved(folder, {}) && width() == emptyWidth;
        }, 4000), "menu remove");
        require(fs::is_regular_file(path), "original EXE preserved");
        log << "removed_via_R=1 empty_restored=1 original_present=1\n";
        settle();
    } catch (...) {
        if (app.own(picker) && IsWindowVisible(picker)) PostMessageW(picker, WM_CLOSE, 0, 0);
        if (app.own(menu) && IsWindowVisible(menu) && app.own(app.window))
            PostMessageW(app.window, WM_CANCELMODE, 0, 0);
        throw;
    }
}

LRESULT CALLBACK coverProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(w, msg, wp, lp);
}

struct Cover {
    HWND owner{}, window{};
    void create() {
        WNDCLASSW wc{};
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"LumaTiles.Probe.Cover";
        wc.lpfnWndProc = coverProc;
        wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(DKGRAY_BRUSH));
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        require(RegisterClassW(&wc) != 0, "register cover");
        owner = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP, 0, 0, 0, 0,
                                nullptr, nullptr, wc.hInstance, nullptr);
        require(owner != nullptr, "cover owner");
        window = CreateWindowExW(0, wc.lpszClassName, L"LumaTiles QA", WS_POPUP, 0, 0, 0, 0,
                                 owner, nullptr, wc.hInstance, nullptr);
        require(window != nullptr, "cover window");
    }
    void place(RECT r, DWORD delay = 220) {
        require(SetWindowPos(window, HWND_TOP, r.left, r.top, r.right-r.left, r.bottom-r.top,
            SWP_NOACTIVATE | SWP_SHOWWINDOW) != FALSE, "place cover");
        UpdateWindow(window);
        if (delay) settle(delay);
    }
    ~Cover() {
        if (window) DestroyWindow(window);
        if (owner) DestroyWindow(owner);
        UnregisterClassW(L"LumaTiles.Probe.Cover", GetModuleHandleW(nullptr));
    }
};

struct Pointer {
    POINT initial{}, last{};
    bool changed{};
    static bool busy() {
        return ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) |
            GetAsyncKeyState(VK_MBUTTON) | GetAsyncKeyState(VK_XBUTTON1) |
            GetAsyncKeyState(VK_XBUTTON2)) & 0x8000) != 0;
    }
    bool untouched() const {
        POINT now{};
        return !busy() && GetCursorPos(&now) && (!changed || (now.x == last.x && now.y == last.y));
    }
    void move(POINT p) {
        require(untouched() && (changed || GetCursorPos(&initial)), "pointer in use");
        INPUT input{};
        input.type = INPUT_MOUSE;
        input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
        input.mi.dx = MulDiv(p.x - GetSystemMetrics(SM_XVIRTUALSCREEN), 65536,
                             GetSystemMetrics(SM_CXVIRTUALSCREEN)) + 1;
        input.mi.dy = MulDiv(p.y - GetSystemMetrics(SM_YVIRTUALSCREEN), 65536,
                             GetSystemMetrics(SM_CYVIRTUALSCREEN)) + 1;
        require(SendInput(1, &input, sizeof input) == 1, "pointer move");
        changed = true;
        last = p;
        settle(40);
        require(untouched(), "pointer repositioned externally");
    }
    ~Pointer() { if (changed && untouched()) SetCursorPos(initial.x, initial.y); }
};

void testEdge(HWND dockWindow, bool reveal, std::ofstream& log) {
    const HWND foreground = GetForegroundWindow();
    const auto topmost = [&] { return (GetWindowLongPtrW(dockWindow, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; };
    RECT panel{};
    luma::edge::Surface surface;
    require(GetWindowRect(dockWindow, &panel) &&
        luma::edge::querySurface(MonitorFromWindow(dockWindow, MONITOR_DEFAULTTONEAREST),
            panel, GetDpiForWindow(dockWindow), surface, true), "edge monitor");
    const auto pad=MulDiv(24,surface.dpi,96);
    InflateRect(&surface.panel,-pad,-pad);
    const auto band = surface.band();
    const POINT hot{(band.left + band.right)/2, (band.top + band.bottom)/2};
    const POINT away{hot.x, panel.top - MulDiv(50, surface.dpi, 96)};
    Cover cover;
    cover.create();
    RECT block = panel;
    InflateRect(&block, 32, 32);
    block.top = away.y-32;
    block.bottom = std::max(block.bottom, band.bottom+1);
    cover.place(block);
    char name[128]{};
    GetClassNameA(WindowFromPoint(hot),name,sizeof(name));
    log<<"class_at_trigger="<<name<<" dock_visible="<<IsWindowVisible(dockWindow)
       <<" dock_topmost="<<topmost()<<" cover_visible="<<IsWindowVisible(cover.window)<<'\n';
    require(!topmost() && WindowFromPoint(hot) == cover.window && IsWindowVisible(dockWindow),
            "ordinary occlusion");
    log << "ordinary_cover=1 foreground_unchanged=" << (foreground == GetForegroundWindow()) << '\n';
    require(foreground == GetForegroundWindow(), "cover focus");
    if (reveal) {
        Pointer pointer;
        require(WindowFromPoint(away) == cover.window, "away point");
        pointer.move(away);
        settle(80);
        const auto start = GetTickCount64();
        log << "trigger=" << hot.x << ',' << hot.y << " taskbar_auto_hide=" << surface.autoHide << '\n';
        pointer.move(hot);
        require(waitFor(topmost, 1500), "edge raise");
        log << "topmost=1 raise_ms=" << GetTickCount64()-start << '\n';
        settle(180);
        require(topmost() && foreground == GetForegroundWindow(), "reveal focus");
        const auto depart = GetTickCount64();
        pointer.move(away);
        require(waitFor([&]{ return !topmost(); }, 1500), "edge return");
        log << "topmost=0 return_ms=" << GetTickCount64()-depart << '\n';
        require(foreground == GetForegroundWindow() && WindowFromPoint(hot) == cover.window,
                "return focus or Z order");
    }
    cover.place(surface.screen);
    require(waitFor([&]{ return !IsWindowVisible(dockWindow); }, 1500), "fullscreen hide");
    log << "fullscreen_hidden=1\n";
    ShowWindow(cover.window, SW_HIDE);
    require(waitFor([&]{ return IsWindowVisible(dockWindow); }, 1500), "fullscreen exit");
    require(foreground == GetForegroundWindow() && !topmost(), "fullscreen focus or Z order");
    log << "restored=1 foreground_unchanged=1\n";
}

bool hiddenState(const Child& app, bool hidden) {
    return app.own(app.window) && (IsWindowVisible(app.window) == FALSE) == hidden &&
           (!hidden || !(GetWindowLongPtrW(app.window, GWL_EXSTYLE) & WS_EX_TOPMOST));
}

bool savedHidden(const fs::path& folder, bool hidden) {
    dock::Config cfg;
    return dock::load(folder.wstring(), cfg) && cfg.hidden == hidden;
}

void switchHidden(const Child& app, const fs::path& folder, bool hide, std::ofstream& log) {
    constexpr auto cls = L"LumaTiles.Settings";
    require(!app.popup(cls) && hiddenState(app, !hide), "unexpected state before tray selection");
    // Exercise the actual tray callback without sending clicks to Explorer.
    app.post(app.window, WM_APP + 10, 0, MAKELPARAM(NIN_SELECT, 1));
    HWND settings{};
    require(waitFor([&] { return (settings = app.popup(cls)) != nullptr; }, 5000),
            "tray settings");
    require(hiddenState(app, !hide), "tray selection changed dock visibility");
    log << "tray_NIN_SELECT_settings=1 initial_hidden=" << !hide << '\n';
    auto button = [&](int id) {
        HWND w{};
        require(waitFor([&] {
            w = GetDlgItem(settings, id);
            return app.own(w) && IsWindowVisible(w) && IsWindowEnabled(w);
        }, 2500), "settings button unavailable");
        return w;
    };
    if(hide)app.post(button(1201), BM_CLICK);
    // A new settings window must offer restoration immediately when hidden.
    HWND toggle = button(1220);
    auto checked = [&](bool expected) {
        DWORD_PTR result{};
        return app.own(toggle) && SendMessageTimeoutW(toggle, BM_GETCHECK, 0, 0,
            SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, 2000, &result) &&
            result == (expected ? BST_CHECKED : BST_UNCHECKED);
    };
    require(checked(!hide), "hide dock switch initially inverted");
    app.post(toggle, BM_CLICK);
    require(waitFor([&] {
        return hiddenState(app, hide) && savedHidden(folder, hide) && checked(hide);
    }, 3000), "hide dock switch did not commit");
    log << "switch_1220_checked=" << hide << " hidden=" << hide << '\n';
    app.post(settings, WM_CLOSE);
    require(waitFor([&] { return !app.popup(cls); }, 3000), "tray settings close");
    app.send(WM_NULL);
    settle(150);
    require(hiddenState(app, hide), "closing settings changed dock visibility");
}

void verifyHiddenEdge(const Child& app, std::ofstream& log) {
    RECT panel{};
    luma::edge::Surface surface;
    require(GetWindowRect(app.window, &panel) &&
        luma::edge::querySurface(MonitorFromWindow(app.window, MONITOR_DEFAULTTONEAREST),
            panel, GetDpiForWindow(app.window), surface, true), "hidden dock monitor");
    const int pad = MulDiv(dock::border, surface.dpi, 96);
    InflateRect(&surface.panel, -pad, -pad);
    const auto band = surface.band();
    const POINT hot{(band.left + band.right)/2, (band.top + band.bottom)/2};
    const POINT away{hot.x, panel.top - MulDiv(50, surface.dpi, 96)};
    require(surface.side() == luma::edge::Surface::Bottom && hot.y < surface.work.bottom,
            "hidden dock trigger location");
    const HWND foreground = GetForegroundWindow();
    Cover cover;
    cover.create();
    RECT block = panel;
    InflateRect(&block, 32, 32);
    block.top = away.y - 32;
    block.bottom = std::max(block.bottom, band.bottom + 1);
    cover.place(block);
    Pointer pointer;
    auto staysHidden = [&](DWORD ms) {
        require(!waitFor([&] { return !hiddenState(app, true); }, ms), "hidden Dock became visible or topmost");
        require(pointer.untouched(), "pointer moved during hidden test");
        return foreground == GetForegroundWindow();
    };
    auto dwell = [&] {
        require(WindowFromPoint(away) == cover.window && WindowFromPoint(hot) == cover.window,
                "hidden dock trigger obscured");
        pointer.move(away);
        settle(80);
        pointer.move(hot);
        require(staysHidden(650), "foreground changed at hidden edge");
        // A separate non-test Dock can also react to the same screen edge.
        // Confirm that this instance cannot receive input, even in that case.
        HWND atEdge=WindowFromPoint(hot);
        DWORD edgePid{};
        require(atEdge && GetWindowThreadProcessId(atEdge,&edgePid) && edgePid!=app.pid,
                "hidden instance captured edge input");
        log << "trigger_still_covered=" << (atEdge==cover.window) << " hit_pid=" << edgePid << '\n';
    };
    dwell();
    log << "hidden_ignores_edge=1 trigger=" << hot.x << ',' << hot.y << '\n';
    cover.place(surface.screen, 0);
    require(staysHidden(500), "hidden dock appeared in fullscreen");
    cover.place(block, 0);
    require(staysHidden(750), "hidden dock appeared on fullscreen exit");
    dwell();
    pointer.move(away);
    log << "hidden_ignores_fullscreen_exit_and_reentry=1 foreground_unchanged=1\n";
}

void verifyTrayMenu(const fs::path& program, const fs::path& folder, std::ofstream& log) {
    fs::create_directories(folder);
    Child app;
    app.start(program, folder, log);
    POINT pos = app.slot(1);
    require(ClientToScreen(app.window, &pos), "tray popup point");
    for (bool hide : {true, false}) {
        app.post(app.window, WM_APP + 10, MAKEWPARAM(pos.x, pos.y), MAKELPARAM(WM_CONTEXTMENU, 1));
        HWND menu{};
        require(waitFor([&] { return (menu = app.popup(L"#32768")) != nullptr; }, 2500),
                "tray context menu");
        app.post(menu, WM_CHAR, hide ? L'H' : L'D', 1);
        if (!waitFor([&] { return !IsWindowVisible(menu); }, 2500)) {
            app.post(app.window, WM_CANCELMODE);
            throw std::runtime_error("tray hide/show mnemonic");
        }
        require(waitFor([&] { return hiddenState(app, hide) && savedHidden(folder, hide); }, 3000),
                "tray hide/show did not commit");
        log << "tray_menu_" << (hide ? 'H' : 'D') << "_hidden=" << hide << '\n';
    }
    require(app.close(), "tray menu clean exit");
}

void testHidden(const fs::path& program, const fs::path& folder, std::ofstream& log) {
    const auto dir = folder / L"hidden";
    fs::create_directories(dir);
    Child app;
    app.start(program, dir, log);
    switchHidden(app, dir, true, log);
    verifyHiddenEdge(app, log);
    require(app.close() && savedHidden(dir, true), "hidden persistence");
    app.start(program, dir, log, true);
    require(hiddenState(app, true) && savedHidden(dir, true), "hidden restart");
    log << "restart_still_hidden=1\n";
    switchHidden(app, dir, false, log);
    require(app.close() && savedHidden(dir, false), "restored visibility persistence");
    log << "restored_visibility_saved=1\n";
    verifyTrayMenu(program, folder / L"tray-menu", log);
}

void chooseOption(const Child& app, WPARAM key, WPARAM value=0) {
    auto p=app.slot(1);
    app.post(app.window,WM_RBUTTONUP,0,MAKELPARAM(p.x,p.y));
    HWND menu{};
    require(waitFor([&]{return (menu=app.popup(L"#32768"))!=nullptr;},2000),"settings menu");
    app.post(menu,WM_CHAR,key,1);
    if(value){
        settle(260);
        auto sub=app.popup(L"#32768");
        require(sub!=nullptr,"settings submenu");
        app.post(sub,WM_CHAR,value,1);
    }
    if(!waitFor([&]{return !IsWindowVisible(menu);},2000)){
        app.post(app.window,WM_CANCELMODE);
        throw std::runtime_error("menu mnemonic");
    }
    settle(250);
}

void verifySettingsEntry(const Child& app,bool populated,std::ofstream& log){
    constexpr auto cls=L"LumaTiles.Settings";
    require(!app.popup(cls),"unexpected settings at startup");
    auto close=[&]{
        HWND settings{};
        require(waitFor([&]{return (settings=app.popup(cls))!=nullptr;},5000),"settings did not open");
        app.post(settings,WM_CLOSE);
        require(waitFor([&]{return !app.popup(cls);},3000),"settings did not close");
        app.send(WM_NULL);
        require(IsWindowVisible(app.window)!=FALSE,"closing settings hid the Dock");
        settle(150);
    };
    RECT r{};
    require(GetClientRect(app.window,&r)!=FALSE,"gear bounds");
    const int pad=MulDiv(dock::border,GetDpiForWindow(app.window),96);
    POINT gear{r.right-pad-MulDiv(31,r.bottom-2*pad,68),r.bottom/2};
    app.mouse(WM_MOUSEMOVE,gear,false);
    app.mouse(WM_LBUTTONDOWN,gear,true);
    app.mouse(WM_LBUTTONUP,gear,false);
    close();
    log<<(populated?"pinned":"empty")<<"_gear_open_and_close=1\n";
    if(populated){
        chooseOption(app,L'P');
        close();
        log<<"menu_open_and_close_settings=1\n";
    }
}

void verifyAccess(const Child& app, std::ofstream& log){
    ComPtr<IAccessible> obj;
    require(SUCCEEDED(AccessibleObjectFromWindow(app.window,DWORD(OBJID_CLIENT),IID_PPV_ARGS(&obj))),"MSAA");
    LONG n{};
    require(SUCCEEDED(obj->get_accChildCount(&n))&&n==4,"MSAA count");
    VARIANT item{},role{};
    item.vt=VT_I4;item.lVal=3;
    BSTR label{};
    require(SUCCEEDED(obj->get_accName(item,&label))&&label&&!wcscmp(label,L"启动测试"),"MSAA name");
    SysFreeString(label);
    require(SUCCEEDED(obj->get_accRole(item,&role))&&role.lVal==ROLE_SYSTEM_PUSHBUTTON,"MSAA role");
    item.lVal=4;
    require(SUCCEEDED(obj->get_accName(item,&label))&&label&&!wcscmp(label,L"统一设置"),"MSAA settings");
    SysFreeString(label);
    require(SUCCEEDED(obj->get_accRole(item,&role))&&role.lVal==ROLE_SYSTEM_PUSHBUTTON,"MSAA settings role");
    log<<"msaa_children=4 last_pin_and_settings_match=1\n";
}

void testSettings(Child& app,const fs::path& program,const fs::path& folder,std::ofstream& log){
    verifyAccess(app,log);
    verifySettingsEntry(app,true,log);
    auto visibleCards=[&](){
        HWND card=nullptr;
        int count=0;
        while((card=FindWindowExW(nullptr,card,L"LumaWidgets.Card",nullptr)))
            if(app.own(card)&&IsWindowVisible(card))++count;
        return count;
    };
    require(visibleCards()==widgets::cardCount,"initial widget group");
    chooseOption(app,L'G',L'2');
    require(visibleCards()==widgets::cardCount-1,"hide calendar through Dock menu");
    chooseOption(app,L'G',L'2');
    require(visibleCards()==widgets::cardCount,"restore calendar through Dock menu");
    chooseOption(app,L'G',L'4');
    require(visibleCards()==widgets::cardCount-1,"hide weather through Dock menu");
    chooseOption(app,L'G',L'4');
    require(visibleCards()==widgets::cardCount,"restore weather through Dock menu");
    chooseOption(app,L'G',L'5');
    require(visibleCards()==widgets::cardCount-1,"hide music through Dock menu");
    chooseOption(app,L'G',L'5');
    require(visibleCards()==widgets::cardCount,"restore music through Dock menu");
    log<<"native_dock_widget_menu=1\n";
    dock::Config c;
    chooseOption(app,L'S',L'3');
    require(dock::load(folder,c)&&c.size==2,"large size");
    chooseOption(app,L'M',L'2');
    require(dock::load(folder,c)&&c.material==1,"clear material");
    log<<"large_and_clear=1\n";
    RECT r{},moved{},after{};
    GetWindowRect(app.window,&r);
    auto handle=app.slot(1);
    handle.y+=MulDiv(36,GetDpiForWindow(app.window),96);
    app.mouse(WM_LBUTTONDOWN,handle,true);
    auto destination=handle;
    MONITORINFO mi{};mi.cbSize=sizeof mi;
    GetMonitorInfoW(MonitorFromWindow(app.window,MONITOR_DEFAULTTONEAREST),&mi);
    destination.x+=mi.rcWork.left-r.left;
    destination.y-=170;
    app.mouse(WM_MOUSEMOVE,destination,true);
    GetWindowRect(app.window,&moved);
    destination.x+=r.left-moved.left;destination.y+=r.top-moved.top;
    app.mouse(WM_LBUTTONUP,destination,false);
    require(waitFor([&]{return dock::load(folder,c)&&c.x==0.&&c.y<1.&&!c.monitor.empty();},2000),"left snap");
    GetWindowRect(app.window,&moved);
    require(app.close(),"exit after snap");
    app.start(program,folder,log);
    GetWindowRect(app.window,&after);
    require(EqualRect(&moved,&after)&&dock::load(folder,c)&&c.size==2&&c.material==1,"geometry restored");
    log<<"left_snap=1 geometry_restored=1 settings_restored=1\n";
    chooseOption(app,L'X');
    require(WaitForSingleObject(app.process,4000)==WAIT_OBJECT_0,"menu exit");
    log<<"exit_menu=1\n";
}

void tapShortcut(const Child& app,const fs::path& receipt,std::ofstream& log){
    POINT p=app.slot(0);
    require(ClientToScreen(app.window,&p) && WindowFromPoint(p)==app.window,"tap blocked");
    Pointer pointer;
    pointer.move(p);
    settle(240);
    require(app.own(app.window)&&pointer.untouched()&&WindowFromPoint(p)==app.window &&
            !GetSystemMetrics(SM_SWAPBUTTON),"tap interrupted");
    INPUT click[2]{};
    click[0].type=click[1].type=INPUT_MOUSE;
    click[0].mi.dwFlags=MOUSEEVENTF_LEFTDOWN;
    click[1].mi.dwFlags=MOUSEEVENTF_LEFTUP;
    require(SendInput(2,click,sizeof(INPUT))==2,"pointer tap");
    require(waitFor([&]{return fs::file_size(receipt)>=sizeof(DWORD);},4000),"tap launch");
    settle(500);
    require(fs::file_size(receipt)==sizeof(DWORD),"tap launched twice");
    log<<"os_pointer_tap=1\n";
}

void test(const fs::path& program, const fs::path& folder, bool edge, bool reveal, bool picker, bool tap,
          std::ofstream& log) {
    const auto receipt = folder / L"launches.bin";
    auto pins = makePins(folder, receipt);
    Child app;
    app.start(program, folder, log);
    if (picker) {
        verifySettingsEntry(app,false,log);
        testPicker(app, folder, pins.back(), log);
    }
    app.drop(pins);
    require(waitFor([&]{ return saved(folder, pins); }, 5000), "three dropped pins");
    settle();
    log << "WM_DROPFILES=1 pins=shortcut,calc,notepad\n";
    if(tap)tapShortcut(app,receipt,log);
    else app.click(0, receipt, 1);
    log << "shortcut_process_count=1\n";
    app.drag(true, false);
    require(saved(folder, pins) && fs::file_size(receipt) == sizeof(DWORD), "cancel rollback");
    log << "cancel_preserved=1\n";
    app.drag(false, true);
    require(saved(folder, pins) && fs::file_size(receipt) == sizeof(DWORD), "outside rollback");
    log << "outside_preserved=1\n";
    app.drag(false, false);
    std::rotate(pins.begin(), pins.begin()+1, pins.end());
    require(saved(folder, pins) && fs::file_size(receipt) == sizeof(DWORD), "sort commit");
    log << "sorted=calc,notepad,shortcut drag_launches=0\n";
    require(app.close(), "first clean exit");
    app.start(program, folder, log);
    require(saved(folder, pins), "restored pins");
    app.click(2, receipt, 2);
    log << "restarted=1 last_slot_launches=1 shortcut_process_count=2\n";
    if (edge) testEdge(app.window, reveal, log);
    if (picker) testSettings(app,program,folder,log);
    require(app.close() && fs::file_size(receipt) == 2*sizeof(DWORD), "final clean exit");
}
} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    int argc{};
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 2;
    const std::vector<std::wstring> args(argv, argv+argc);
    LocalFree(argv);
    if (argc == 3 && args[1] == L"--launched") return launched(args[2]);
    if (argc < 3) return 2;
    bool edge{}, reveal{}, picker{}, tap{}, hidden{};
    for (int i = 3; i < argc; ++i) {
        if (args[i] == L"--edge") edge = true;
        else if (args[i] == L"--reveal") edge = reveal = true;
        else if (args[i] == L"--picker") picker = true;
        else if (args[i] == L"--tap") tap = true;
        else if (args[i] == L"--hidden") hidden = true;
        else return 2;
    }
    std::ofstream log;
    int result = 1;
    if (FAILED(OleInitialize(nullptr))) return 3;
    try {
        const auto program = fs::absolute(args[1]).lexically_normal();
        const auto folder = fs::absolute(args[2]).lexically_normal();
        require(fs::is_regular_file(program) && !_wcsicmp(program.filename().c_str(), L"LumaTiles.exe"),
                "LumaTiles.exe path");
        fs::create_directories(folder);
        require(fs::is_empty(folder), "empty evidence directory");
        log.open(folder / L"probe.log");
        require(log.good(), "log");
        log << std::unitbuf;
        const auto start = GetTickCount64();
        if (!hidden || edge || picker || tap)
            test(program, folder, edge, reveal, picker, tap, log);
        if (hidden) testHidden(program, folder, log);
        log << "elapsed_ms=" << GetTickCount64()-start << "\nok=1\n";
        if (log) result = 0;
    } catch (const std::exception& e) {
        log << "failed=" << e.what() << "\nok=0\n";
    }
    OleUninitialize();
    return result;
}

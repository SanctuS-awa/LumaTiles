#include "Edge.h"
#include "DesktopLayer.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <algorithm>
#include <cstdlib>

namespace luma {
namespace {
constexpr UINT kRefresh = WM_APP + 60, kResume = WM_APP + 61;
constexpr UINT_PTR kCheckTimer = 60, kInputTimer = 61, kIntentTimer = 62, kRetryListener = 63;
constexpr UINT kDwellMs = 140, kLeaveMs = 220;
constexpr USHORT kDesktop = 1, kMouse = 2;
thread_local Edge* active = nullptr;

LONG dip(int value, UINT dpi) { return MulDiv(value, static_cast<int>(dpi), 96); }

bool mouseDown() {
    return ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) |
             GetAsyncKeyState(VK_MBUTTON) | GetAsyncKeyState(VK_XBUTTON1) |
             GetAsyncKeyState(VK_XBUTTON2)) & 0x8000) != 0;
}

bool shellSurface(HWND w) {
    wchar_t name[64]{};
    GetClassNameW(w, name, 64);
    return !lstrcmpW(name, L"Progman") || !lstrcmpW(name, L"WorkerW") ||
           !lstrcmpW(name, L"Shell_TrayWnd") || !lstrcmpW(name, L"Shell_SecondaryTrayWnd");
}

// MyDockFinder uses a full-width layered HWND whose transparent upper half
// is reserved for magnification. Measure the actual resting input strip,
// without writing to the shell's work area or changing the other dock.
bool companion(HWND w) {
    wchar_t name[64]{};
    return GetClassNameW(w,name,64) && !lstrcmpiW(name,L"MyDockAPP");
}
void reserveCompanion(RECT screen,RECT& work,UINT dpi) {
    HWND bar{};
    while((bar=FindWindowExW(nullptr,bar,L"MyDockAPP",nullptr))!=nullptr){
        RECT r{};
        if(!IsWindowVisible(bar) || !GetWindowRect(bar,&r) ||
            !(GetWindowLongPtrW(bar,GWL_EXSTYLE)&WS_EX_TOPMOST) ||
            r.top<screen.bottom-(screen.bottom-screen.top)/3 ||
            r.bottom<screen.bottom-dip(48,dpi) || r.top>=work.bottom ||
            r.right<=work.left || r.left>=work.right)continue;
        const LONG x=(std::max(r.left,work.left)+std::min(r.right,work.right))/2;
        LONG y=std::min(screen.bottom,r.bottom)-1;
        while(y>=r.top && WindowFromPoint({x,y})!=bar)y-=dip(4,dpi);
        if(y<r.top)continue;
        LONG lo=r.top;
        while(lo<y){
            const LONG mid=lo+(y-lo)/2;
            if(WindowFromPoint({x,mid})==bar)y=mid;
            else lo=mid+1;
        }
        work.bottom=std::min(work.bottom,lo-dip(4,dpi));
    }
}

// Walk top-level windows in Z order. A temporarily raised panel may be
// above a newly fullscreen app, so continue past the panel for that check.
struct Probe {
    HWND panel;
    const edge::Surface& surface;
    HWND desktop=nullptr;
    bool above = true, covered = false, fullyCovered = false;
    bool fullscreen = false, checkedCenter = false;
};

BOOL CALLBACK inspect(HWND w, LPARAM context) {
    auto& probe = *reinterpret_cast<Probe*>(context);
    if(w==probe.desktop)return FALSE;
    if (w == probe.panel) {
        probe.above = false;
        return !probe.checkedCenter;
    }
    if (!IsWindowVisible(w) || IsIconic(w)) return TRUE;
    RECT frame{};
    const RECT& screen = probe.surface.screen;
    if (!GetWindowRect(w, &frame) || !edge::overlaps(screen, frame)) return TRUE;
    if (GetAncestor(w, GA_ROOTOWNER) == probe.panel || shellSurface(w)) return TRUE;
    if (probe.surface.followPanel && companion(w) &&
        probe.surface.panel.bottom<=probe.surface.work.bottom && frame.top>=screen.top+2*(screen.bottom-screen.top)/3)
        return TRUE;
    const LONG_PTR ex = GetWindowLongPtrW(w, GWL_EXSTYLE);
    if (ex & WS_EX_LAYERED) {
        BYTE alpha{};
        DWORD flags{};
        if ((ex & WS_EX_TRANSPARENT) ||
            (GetLayeredWindowAttributes(w, nullptr, &alpha, &flags) &&
             (flags & LWA_ALPHA) && !alpha)) return TRUE;
    }
    DWORD cloaked{};
    if (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) &&
        cloaked) return TRUE;
    const RECT windowBounds=frame;
    RECT visible{};
    if (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &visible,
                                        sizeof visible))) frame = visible;
    if (probe.above && edge::overlaps(probe.surface.panel, frame)) {
        probe.covered = true;
        // Multiple partial rectangles do not prove occlusion. Neither does
        // the bounding box of a translucent, layered or irregular window.
        if (!(ex & (WS_EX_LAYERED | WS_EX_TRANSPARENT)) &&
            edge::contains(frame, probe.surface.panel)) {
            RECT region{};
            const int kind=GetWindowRgnBox(w,&region);
            OffsetRect(&region,windowBounds.left,windowBounds.top);
            if (kind==ERROR || (kind==SIMPLEREGION && edge::contains(region,probe.surface.panel)))
                probe.fullyCovered = true;
        }
    }
    const POINT center{(screen.left + screen.right) / 2, (screen.top + screen.bottom) / 2};
    if (!probe.checkedCenter && !(ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) &&
        PtInRect(&frame, center)) {
        probe.checkedCenter = true;
        RECT client{};
        if (GetClientRect(w, &client)) {
            MapWindowPoints(w, nullptr, reinterpret_cast<POINT*>(&client), 2);
            const auto style = GetWindowLongPtrW(w, GWL_STYLE);
            probe.fullscreen = edge::coversScreen(screen, frame, client,
                IsZoomed(w) && (style & WS_CAPTION) == WS_CAPTION);
        }
    }
    return !probe.fullscreen && !(probe.checkedCenter && (!probe.above || probe.fullyCovered));
}
} // namespace

bool edge::querySurface(HMONITOR monitor, RECT panel, UINT dpi, Surface& out, bool followPanel) {
    MONITORINFO info{};
    info.cbSize = sizeof info;
    if (!GetMonitorInfoW(monitor, &info)) return false;
    APPBARDATA bar{};
    bar.cbSize = sizeof bar;
    bar.uEdge = ABE_BOTTOM;
    bar.rc = info.rcMonitor;
    bool automatic = SHAppBarMessage(ABM_GETAUTOHIDEBAREX, &bar) != 0;
    // Some secondary taskbars report only the shell-wide preference.
    if (!automatic && info.rcMonitor.bottom - info.rcWork.bottom <= dip(4, dpi))
        automatic = (SHAppBarMessage(ABM_GETSTATE, &bar) & ABS_AUTOHIDE) != 0;
    out = {info.rcMonitor, info.rcWork, panel, dpi ? dpi : 96, automatic,followPanel};
    if(followPanel)reserveCompanion(out.screen,out.work,out.dpi);
    return true;
}

edge::Surface::Side edge::Surface::side() const {
    if (!followPanel) return Bottom;
    const LONG distances[] = {work.bottom-panel.bottom, panel.top-work.top,
                              panel.left-work.left, work.right-panel.right};
    return static_cast<Side>(std::min_element(distances,distances+4)-distances);
}

RECT edge::Surface::band() const {
    const LONG width = std::min({panel.right - panel.left, work.right - work.left, dip(464, dpi)});
    const LONG left = followPanel ? std::clamp((panel.left+panel.right-width)/2,work.left,work.right-width)
                                  : work.left + (work.right - work.left - width) / 2;
    const LONG thickness = dip(4,dpi);
    if (side() == Top) return {left,work.top,left+width,work.top+thickness};
    if (side() == Left || side() == Right) {
        const LONG x = side() == Left ? work.left : work.right-thickness;
        return {x,std::max(panel.top,work.top),x+thickness,std::min(panel.bottom,work.bottom)};
    }
    const LONG bottom = autoHide ? std::min(work.bottom, screen.bottom - dip(64, dpi)) : work.bottom;
    return {left, std::max(work.top, bottom - dip(4, dpi)), left + width, bottom};
}

bool edge::Surface::hit(POINT p, bool seam) const {
    const RECT area = band();
    return !seam && PtInRect(&area, p);
}

bool edge::Surface::nearby(POINT p) const {
    RECT bounds = panel;
    InflateRect(&bounds, dip(16, dpi), dip(16, dpi));
    return PtInRect(&bounds, p) && PtInRect(&work, p);
}

bool edge::overlaps(RECT panel, RECT frame) {
    RECT intersection{};
    return IntersectRect(&intersection, &panel, &frame) != FALSE;
}

bool edge::contains(RECT frame, RECT area) {
    return frame.left <= area.left && frame.top <= area.top &&
           frame.right >= area.right && frame.bottom >= area.bottom;
}

bool edge::coversScreen(RECT screen, RECT frame, RECT client, bool maximizedWithCaption) {
    return !maximizedWithCaption && contains(frame, screen) && contains(client, screen);
}

void edge::Intent::reset(bool requireExit) {
    phase_ = Idle;
    deadline_ = 0;
    requireExit_ = requireExit;
}

void edge::Intent::reveal(ULONGLONG now) {
    phase_ = Leaving;
    deadline_ = now + 3500;
    requireExit_ = false;
}

void edge::Intent::observe(POINT p, bool hot, bool nearPanel, bool buttons, bool busy,
                           UINT dpi, ULONGLONG now) {
    if (raised()) {
        if (hot || nearPanel || busy) {
            phase_ = Up;
            deadline_ = 0;
        } else if (phase_ != Leaving) {
            phase_ = Leaving;
            deadline_ = now + kLeaveMs;
        } else if (now >= deadline_) {
            reset(false);
        }
        return;
    }
    if (!hot || busy || buttons) {
        reset(hot);
        return;
    }
    if (requireExit_) return;
    const LONG tolerance = dip(3, dpi);
    if (phase_ != Dwelling || std::abs(p.x - anchor_.x) > tolerance ||
        std::abs(p.y - anchor_.y) > tolerance) {
        phase_ = Dwelling;
        anchor_ = p;
        deadline_ = now + kDwellMs;
    } else if (now >= deadline_) {
        phase_ = Up;
        deadline_ = 0;
    }
}

bool Edge::start(HWND hwnd, int insetDip, bool followPanel) {
    if (active || !hwnd || GetWindowThreadProcessId(hwnd, nullptr) != GetCurrentThreadId())
        return false;
    hwnd_ = hwnd;
    insetDip_ = std::max(0, insetDip);
    followPanel_ = followPanel;
    active = this;
    // Out-of-context notifications run on this UI thread. None of these
    // callbacks is a keyboard or mouse hook, and nothing enters other apps.
    constexpr DWORD ranges[][2] = {
        {EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND},
        {EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND},
        {EVENT_OBJECT_DESTROY, EVENT_OBJECT_HIDE},
        {EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE},
        {EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED},
        {EVENT_SYSTEM_DESKTOPSWITCH, EVENT_SYSTEM_DESKTOPSWITCH}
    };
    static_assert(sizeof ranges / sizeof ranges[0] == sizeof hooks_ / sizeof hooks_[0]);
    unsigned index = 0;
    for (const auto& range : ranges) {
        const auto hook = SetWinEventHook(range[0], range[1], nullptr, onEvent, 0, 0,
                                           WINEVENT_OUTOFCONTEXT);
        if (!hook) {
            stop();
            return false;
        }
        hooks_[index++] = hook;
    }
    dirty_ = true;
    refresh();
    if (!monitor_ || (covered_ && !raw_)) {
        stop();
        return false;
    }
    return true;
}

void Edge::stop() {
    if (!hwnd_) return;
    active = nullptr;
    for (auto& hook : hooks_) {
        if (hook) UnhookWinEvent(hook);
        hook = nullptr;
    }
    listen(false);
    KillTimer(hwnd_, kCheckTimer);
    KillTimer(hwnd_, kInputTimer);
    KillTimer(hwnd_, kIntentTimer);
    KillTimer(hwnd_, kRetryListener);
    hwnd_ = nullptr;
    monitor_ = nullptr;
    surface_ = {};
    intent_.reset(false);
    armed_ = 0;
    fullscreen_ = covered_ = fullyCovered_ = busy_ = raw_ = false;
    pendingCheck_ = pendingInput_ = posted_ = dirty_ = false;
}

void CALLBACK Edge::onEvent(HWINEVENTHOOK, DWORD event, HWND window, LONG object,
                            LONG child, DWORD, DWORD) {
    if (!active || active->posted_ || active->pendingCheck_ || window == active->hwnd_) return;
    if (event >= EVENT_OBJECT_CREATE && (object != OBJID_WINDOW || child != 0 ||
        !window || (GetWindowLongPtrW(window, GWL_STYLE) & WS_CHILD))) return;
    if (window && GetAncestor(window, GA_ROOTOWNER) == active->hwnd_) return;
    active->posted_ = PostMessageW(active->hwnd_, kRefresh, 0, 0) != FALSE;
}

bool Edge::listen(bool enable) {
    if (raw_ == enable) return true;
    // Windows permits one target per raw device class per process. Do not
    // take over or remove an existing mouse subscription owned by a sibling.
    RAWINPUTDEVICE devices[32]{};
    UINT count = 32;
    count = GetRegisteredRawInputDevices(devices, &count, sizeof(RAWINPUTDEVICE));
    if (count == UINT(-1)) return false;
    for (UINT i = 0; i < count; ++i) {
        const auto& d = devices[i];
        if (d.usUsagePage != kDesktop || d.usUsage != kMouse) continue;
        if (enable || d.hwndTarget != hwnd_) {
            raw_ = false;
            return !enable;
        }
    }
    RAWINPUTDEVICE device{kDesktop, kMouse, static_cast<DWORD>(enable ? RIDEV_INPUTSINK : RIDEV_REMOVE),
                          enable ? hwnd_ : nullptr};
    if (!RegisterRawInputDevices(&device, 1, sizeof device)) return false;
    raw_ = enable;
    if (!enable && pendingInput_) {
        KillTimer(hwnd_, kInputTimer);
        pendingInput_ = false;
    }
    return true;
}

bool Edge::hit(POINT p) const {
    if (!surface_.hit(p, false)) return false;
    switch (surface_.side()) {
    case edge::Surface::Left: p.x=surface_.screen.left-1; break;
    case edge::Surface::Right: p.x=surface_.screen.right; break;
    case edge::Surface::Top: p.y=surface_.screen.top-1; break;
    default: p.y=surface_.screen.bottom;
    }
    return !MonitorFromPoint(p, MONITOR_DEFAULTTONULL);
}

void Edge::reveal() {
    if (!hwnd_) return;
    refresh();
    if (!covered_ || fullscreen_) return;
    intent_.reveal(GetTickCount64());
    syncTimer();
}

void Edge::scheduleCheck() {
    if (!pendingCheck_) pendingCheck_ = SetTimer(hwnd_, kCheckTimer, 40, nullptr) != 0;
}

void Edge::refresh() {
    RECT panel{};
    const auto monitor = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
    const UINT dpi = GetDpiForWindow(hwnd_);
    const RECT previous = surface_.band();
    if (!GetWindowRect(hwnd_, &panel)) return;
    // The HWND includes the transparent shadow margin, which can extend
    // below the work area even when the entire glass is occluded.
    const LONG pad = dip(insetDip_, dpi);
    if (pad > 0 && panel.right - panel.left > 2 * pad && panel.bottom - panel.top > 2 * pad)
        InflateRect(&panel, -pad, -pad);
    if (dirty_ || dpi != surface_.dpi || monitor != monitor_) {
        if (!edge::querySurface(monitor, panel, dpi, surface_, followPanel_)) return;
        monitor_ = monitor;
        dirty_ = false;
    }
    surface_.panel = panel;
    Probe probe{hwnd_, surface_};
    // During Win+D the foreground icon host occludes windows under it.
    // A fullscreen application behind it must not suppress desktop widgets.
    const HWND desktop=luma::desktop::host();
    if(luma::desktop::foreground(desktop,GetForegroundWindow()))probe.desktop=desktop;
    EnumWindows(inspect, reinterpret_cast<LPARAM>(&probe));
    fullscreen_ = probe.fullscreen;
    const bool visible = IsWindowVisible(hwnd_) && !IsIconic(hwnd_);
    covered_ = probe.covered && !fullscreen_ && visible;
    fullyCovered_ = covered_ && probe.fullyCovered;
    const RECT current = surface_.band();
    if (fullscreen_ || !visible || (!covered_ && !raised())) {
        intent_.reset(true);
    } else if (!raised() && (!raw_ || !EqualRect(&previous, &current))) {
        POINT p{};
        intent_.reset(!GetCursorPos(&p) || hit(p));
    }
    // A new subscription can fail transiently when Explorer is restarting.
    // Keep fullscreen notifications live and retry without a polling loop.
    if(!listen(!busy_ && !fullscreen_ && (covered_ || raised())))
        SetTimer(hwnd_,kRetryListener,3000,nullptr);
    else KillTimer(hwnd_,kRetryListener);
    syncTimer();
}

void Edge::setBusy(bool busy) {
    if (!hwnd_ || busy == busy_) return;
    busy_ = busy;
    if (!raised()) intent_.reset(true);
    if (busy_) {
        listen(false);
        if (raised()) intent_.observe({}, false, false, false, true, surface_.dpi, 0);
        syncTimer();
    } else {
        // Re-read the window's final monitor, position and DPI after the
        // host commits or cancels a drag, before using the hit area again.
        if (!PostMessageW(hwnd_, kResume, 0, 0)) scheduleCheck();
    }
}

void Edge::syncTimer() {
    const auto deadline = intent_.deadline();
    if (armed_ == deadline) return;
    if (armed_) KillTimer(hwnd_, kIntentTimer);
    armed_ = 0;
    if (deadline) {
        const auto now = GetTickCount64();
        const UINT delay = now < deadline ? static_cast<UINT>(deadline - now) : USER_TIMER_MINIMUM;
        if (SetTimer(hwnd_, kIntentTimer, delay, nullptr)) armed_ = deadline;
    }
}

void Edge::sample() {
    // A raw-input timer can win the race with a dwell timer. In either case,
    // recheck real occlusion and fullscreen state just before a possible raise.
    if (!raised() && intent_.deadline() && GetTickCount64() >= intent_.deadline()) refresh();
    if (busy_ || fullscreen_ || !raw_ || (!covered_ && !raised())) return;
    const bool wasRaised = raised();
    POINT p{};
    if (!GetCursorPos(&p)) {
        intent_.reset(true);
    } else {
        const bool hot = hit(p);
        intent_.observe(p, hot, surface_.nearby(p), hot && mouseDown(), busy_, surface_.dpi,
                        GetTickCount64());
    }
    syncTimer();
    if (wasRaised && !raised()) scheduleCheck();
}

bool Edge::message(UINT msg, WPARAM wp, LPARAM) {
    if (!hwnd_) return false;
    switch (msg) {
    case WM_INPUT:
        // Coalesce a burst into one position check without retaining input.
        if (raw_ && !pendingInput_)
            pendingInput_ = SetTimer(hwnd_, kInputTimer, USER_TIMER_MINIMUM, nullptr) != 0;
        return true;
    case kRefresh:
        posted_ = false;
        scheduleCheck();
        return true;
    case kResume:
        if (!busy_) {
            refresh();
            if (raised()) sample();
        }
        return true;
    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE:
    case WM_DPICHANGED:
    case WM_POWERBROADCAST:
        dirty_ = true;
        [[fallthrough]];
    case WM_WINDOWPOSCHANGED:
    case WM_SHOWWINDOW:
        scheduleCheck();
        return true;
    case WM_TIMER:
        if (wp == kRetryListener) {
            KillTimer(hwnd_, wp);
            refresh();
        } else if (wp == kCheckTimer) {
            KillTimer(hwnd_, wp);
            pendingCheck_ = false;
            refresh();
        } else if (wp == kInputTimer) {
            KillTimer(hwnd_, wp);
            pendingInput_ = false;
            sample();
        } else if (wp == kIntentTimer) {
            KillTimer(hwnd_, wp);
            armed_ = 0;
            sample();
        } else return false;
        return true;
    default:
        return false;
    }
}
} // namespace luma

#include "Panel.h"
#include <commctrl.h>
#include <objidl.h>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>
using std::min;
using std::max;
#include <gdiplus.h>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "gdiplus.lib")

namespace luma {
namespace {

constexpr int panelWidth = 364, panelHeight = 664;
constexpr int firstSliderY = 305, rowHeight = 29;
constexpr DWORD windowStyle = WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN | WS_MINIMIZEBOX;
constexpr DWORD toolStyle = WS_EX_APPWINDOW;
enum Id {
    Scene = 100, Image = Scene + 5, Wallpaper, Capture, Simple,
    Shape = 110, Preset = 120, View = 130,
    Reset = 140, Refraction, Dispersion, Hold, Adaptive, Exit,
    Slider = 150
};
struct Button { int id, x, y, w; const wchar_t* text; };
constexpr Button buttons[] = {
    {Image, 247, 9, 101, L"打开图片…"},
    {Scene, 16, 45, 63, L"斜纹"}, {Scene+1, 83, 45, 63, L"亮色"},
    {Scene+2, 150, 45, 63, L"暗色"}, {Scene+3, 217, 45, 63, L"网格"},
    {Scene+4, 284, 45, 64, L"照片"},
    {Wallpaper, 16, 79, 96, L"桌面壁纸"}, {Simple, 116, 79, 96, L"简化材质"},
    {Capture, 216, 79, 132, L"启用屏幕采集…"},
    {Shape, 80, 154, 64, L"标准"}, {Shape+1, 148, 154, 64, L"短条"},
    {Shape+2, 216, 154, 64, L"长条"}, {Shape+3, 284, 154, 64, L"方片"},
    {Preset, 80, 189, 87, L"均衡"}, {Preset+1, 171, 189, 86, L"清透"},
    {Preset+2, 261, 189, 87, L"厚晶"},
    {View, 80, 224, 87, L"成像"}, {View+1, 171, 224, 86, L"法线"},
    {View+2, 261, 224, 87, L"直达位移"},
    {Reset, 247, 269, 101, L"恢复默认"},
    {Refraction, 16, 575, 80, L"折射"}, {Dispersion, 100, 575, 80, L"色散"},
    {Hold, 184, 575, 80, L"固定按压"}, {Adaptive, 268, 575, 80, L"自适应"},
    {Exit, 258, 622, 90, L"退出程序"}
};

// Every slider uses integer ticks so keyboard input and the displayed precision agree.
struct Parameter { const wchar_t* label; int lo, hi, scale; const wchar_t* format; };
constexpr Parameter params[] = {
    {L"折射率",   100, 200, 100, L"%.2f"},
    {L"厚度",     200, 800, 1000, L"%.3f"},
    {L"拱高",       0, 300, 1000, L"%.3f"},
    {L"粗糙度",     0, 250, 1000, L"%.3f"},
    {L"光照角度",   0, 360, 1, L"%.0f°"},
    {L"反射强度",   0, 200, 100, L"%.2f×"},
    {L"色散幅度",   0, 200, 10000, L"%.4f"},
    {L"按压力度",   0, 100, 100, L"%.2f"},
    {L"响应速度",  40, 200, 100, L"%.2f×"}
};
constexpr int numParams = static_cast<int>(std::size(params));

float& property(Settings& s, int i) {
    auto& m = s.mat;
    float* fields[] = {&m.ior, &m.thickness, &m.sag, &m.roughness, &m.lightAngle,
        &m.reflection, &m.dispersion, &s.pressure, &s.response};
    static_assert(std::size(fields) == numParams);
    return *fields[i];
}

// A skipped native paint can leave TBM_GETTHUMBRECT at its original position.
// Use the same geometry for painting and hit testing, independent of that cache.
struct Track {
    int left, right, lo, hi, tick;
    int thumb() const { return left + MulDiv(tick-lo, right-left, hi-lo); }
    int value(int x) const { return lo + MulDiv(std::clamp(x,left,right)-left, hi-lo, right-left); }
};

struct Palette {
    COLORREF bg = RGB(248,249,251), ink = RGB(28,35,46), subtle = RGB(82,95,111);
    COLORREF bed = RGB(233,237,242), hover = RGB(222,228,237), rule = RGB(212,219,228);
    COLORREF accent = RGB(9,98,173), on = RGB(255,255,255), active = RGB(4,76,142);
    COLORREF stop = RGB(175,48,39), rail = RGB(191,202,215);
    void refresh() {
        HIGHCONTRASTW hc{sizeof(hc)};
        *this = Palette{};
        if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) &&
            (hc.dwFlags & HCF_HIGHCONTRASTON)) {
            bg = bed = hover = GetSysColor(COLOR_WINDOW);
            ink = subtle = rule = rail = GetSysColor(COLOR_WINDOWTEXT);
            active = stop = accent = GetSysColor(COLOR_HIGHLIGHT);
            on = GetSysColor(COLOR_HIGHLIGHTTEXT);
        }
    }
};

void fill(HDC dc, RECT r, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

void rounded(HDC dc, RECT r, int radius, COLORREF color) {
    using namespace Gdiplus;
    int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 0 || h <= 0) return;
    int d = std::min({2*radius, w, h});
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    SolidBrush brush(Color(GetRValue(color), GetGValue(color), GetBValue(color)));
    if (d == w && d == h) {
        g.FillEllipse(&brush, r.left, r.top, w, h);
        return;
    }
    GraphicsPath path;
    path.AddArc(r.left, r.top, d, d, 180.f, 90.f);
    path.AddArc(r.right-d, r.top, d, d, 270.f, 90.f);
    path.AddArc(r.right-d, r.bottom-d, d, d, 0.f, 90.f);
    path.AddArc(r.left, r.bottom-d, d, d, 90.f, 90.f);
    path.CloseFigure();
    g.FillPath(&brush, &path);
}

void label(HDC dc, RECT r, HFONT font, COLORREF color, const wchar_t* text, UINT align = 0) {
    auto old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, text, -1, &r, align | DT_NOPREFIX | DT_END_ELLIPSIS |
              ((align & DT_WORDBREAK) ? 0 : DT_VCENTER | DT_SINGLELINE));
    SelectObject(dc, old);
}

// Only buffer the dirty region, including when a control scrolls into view.
template<typename Paint>
void buffered(HDC dest, RECT clip, Paint draw) {
    int w = clip.right-clip.left, h = clip.bottom-clip.top;
    if (w <= 0 || h <= 0) return;
    HDC dc = CreateCompatibleDC(dest);
    HBITMAP bitmap = CreateCompatibleBitmap(dest, w, h);
    if (dc && bitmap) {
        auto old = SelectObject(dc, bitmap);
        SetViewportOrgEx(dc, -clip.left, -clip.top, nullptr);
        draw(dc);
        BitBlt(dest, clip.left, clip.top, w, h, dc, clip.left, clip.top, SRCCOPY);
        SelectObject(dc, old);
    } else draw(dest);
    if (bitmap) DeleteObject(bitmap);
    if (dc) DeleteDC(dc);
}

} // namespace

struct Panel::Impl {
    HWND window{}, owner{}, hot{};
    HWND sliding{};
    int grabOffset = 0;
    Settings* settings{};
    Settings beforeDrag{};
    UINT change{}, dpi = 96;
    ULONG_PTR graphics{};
    Palette colors;
    HFONT heading{}, body{}, number{}, hint{};
    int width = panelWidth, scroll = 0, maxScroll = 0;
    bool arranging = false, capturing = false;
    std::wstring message;

    ~Impl() {
        if (window) DestroyWindow(window);
        releaseFonts();
        if (graphics) Gdiplus::GdiplusShutdown(graphics);
    }

    int px(int d) const { return MulDiv(d, static_cast<int>(dpi), 96); }
    int x(int d) const { return MulDiv(d, width, panelWidth); }
    RECT box(int l, int t, int w, int h) const {
        return {x(l), px(t)-scroll, x(l+w), px(t+h)-scroll};
    }
    void releaseFonts() {
        for (auto f : {heading, body, number, hint}) if (f) DeleteObject(f);
    }
    void fonts() {
        auto make = [&](int size, int weight, const wchar_t* family) {
            return CreateFontW(-px(size), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, family);
        };
        releaseFonts();
        heading = make(15, FW_SEMIBOLD, L"Microsoft YaHei UI");
        body = make(13, FW_NORMAL, L"Microsoft YaHei UI");
        number = make(14, FW_SEMIBOLD, L"Segoe UI");
        hint = make(12, FW_NORMAL, L"Microsoft YaHei UI");
    }
    RECT bounds(HMONITOR monitor, int left, int top) const {
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(monitor, &mi);
        auto area = mi.rcWork;
        RECT r{0, 0, px(panelWidth), px(panelHeight)};
        AdjustWindowRectExForDpi(&r, windowStyle, FALSE, toolStyle, dpi);
        int w = std::min(r.right-r.left, area.right-area.left);
        int h = std::min(r.bottom-r.top, area.bottom-area.top-px(12));
        int l = std::clamp<int>(left, area.left, area.right-w);
        int t = std::clamp<int>(top, area.top, area.bottom-h);
        return {l,t,l+w,t+h};
    }
    void fit(RECT target) {
        auto r = bounds(MonitorFromRect(&target, MONITOR_DEFAULTTONEAREST), target.left, target.top);
        SetWindowPos(window, nullptr, r.left, r.top, r.right-r.left, r.bottom-r.top,
                     SWP_NOACTIVATE | SWP_NOZORDER);
        arrange();
    }
    bool controls() {
        for (auto& b : buttons) {
            HWND item = CreateWindowExW(0, WC_BUTTONW, b.text,
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                0,0,0,0,window,reinterpret_cast<HMENU>(INT_PTR(b.id)),nullptr,nullptr);
            if (!item || !SetWindowSubclass(item, childProc, 1, reinterpret_cast<DWORD_PTR>(this))) return false;
        }
        for (int i = 0; i < numParams; ++i) {
            HWND item = CreateWindowExW(0, TRACKBAR_CLASSW, params[i].label,
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS,
                0,0,0,0,window,reinterpret_cast<HMENU>(INT_PTR(Slider+i)),nullptr,nullptr);
            if (!item || !SetWindowSubclass(item, childProc, 1, reinterpret_cast<DWORD_PTR>(this))) return false;
            SendMessageW(item, TBM_SETRANGE, FALSE, MAKELPARAM(params[i].lo, params[i].hi));
            SendMessageW(item, TBM_SETPAGESIZE, 0, (params[i].hi-params[i].lo)/10);
        }
        return true;
    }
    void arrange() {
        if (arranging) return;
        arranging = true;
        RECT r{};
        GetClientRect(window, &r);
        maxScroll = std::max(0, px(panelHeight)-static_cast<int>(r.bottom));
        scroll = std::clamp(scroll, 0, maxScroll);
        SCROLLINFO si{sizeof(si), SIF_RANGE | SIF_PAGE | SIF_POS, 0,
                      px(panelHeight)-1, static_cast<UINT>(r.bottom), scroll};
        SetScrollInfo(window, SB_VERT, &si, TRUE);
        GetClientRect(window, &r);
        width = r.right;
        auto move = [this](int id, RECT b) {
            SetWindowPos(GetDlgItem(window, id), nullptr, b.left,b.top,b.right-b.left,b.bottom-b.top,
                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
        };
        for (auto& b : buttons) move(b.id, box(b.x, b.y, b.w, 29));
        for (int i = 0; i < numParams; ++i) move(Slider+i, box(88, firstSliderY+i*rowHeight, 199, rowHeight));
        RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
        arranging = false;
    }
    void scrollTo(int y) {
        y = std::clamp(y, 0, maxScroll);
        if (y == scroll) return;
        scroll = y;
        arrange();
    }
    void reveal(HWND child) {
        if (!maxScroll) return;
        RECT r{}, page{};
        GetWindowRect(child, &r);
        MapWindowPoints(nullptr, window, reinterpret_cast<POINT*>(&r), 2);
        GetClientRect(window, &page);
        if (r.top < 0) scrollTo(scroll + r.top - px(6));
        else if (r.bottom > page.bottom) scrollTo(scroll + r.bottom - page.bottom + px(6));
    }

    bool selected(int id) const {
        auto& s = *settings;
        if (id < Shape) return id == Scene + s.scene;
        if (id < Preset) return id == Shape + s.shape;
        if (id < View) return id == Preset + s.preset;
        if (id < Reset) return id == View + s.view;
        return (id == Refraction && s.refraction) || (id == Dispersion && s.dispersion)
            || (id == Hold && s.hold) || (id == Adaptive && s.mat.adaptive);
    }
    Track track(HWND child) const {
        int i = GetDlgCtrlID(child) - Slider;
        const auto& p = params[i];
        int hi = p.hi;
        if (i == 2) hi = std::min(hi, int(std::lround(settings->mat.thickness*p.scale)));
        int tick = int(std::lround(property(*settings, i)*p.scale));
        RECT r{};
        GetClientRect(child, &r);
        int inset = px(8);
        return {inset, std::max(inset+1, int(r.right)-inset), p.lo, hi, std::clamp(tick,p.lo,hi)};
    }
    void syncTrack(HWND control) const {
        auto t = track(control);
        if (SendMessageW(control, TBM_GETRANGEMAX, 0, 0) != t.hi)
            SendMessageW(control, TBM_SETRANGEMAX, FALSE, t.hi);
        if (SendMessageW(control, TBM_GETPOS, 0, 0) != t.tick)
            SendMessageW(control, TBM_SETPOS, FALSE, t.tick);
        InvalidateRect(control, nullptr, FALSE);
    }
    void sync() {
        if (!window) return;
        if (capturing != (settings->scene == 7)) {
            capturing = settings->scene == 7;
            SetDlgItemTextW(window, Capture, capturing ? L"停止屏幕采集" : L"启用屏幕采集…");
        }
        for (int i = 0; i < numParams; ++i) syncTrack(GetDlgItem(window, Slider+i));
        RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    }
    void notify(WPARAM code = 0) const { PostMessageW(owner, change, code, 0); }
    void applySlider(HWND child) {
        int i = GetDlgCtrlID(child) - Slider;
        if (i < 0 || i >= numParams) return;
        auto& s = *settings;
        int tick = static_cast<int>(SendMessageW(child, TBM_GETPOS, 0, 0));
        if (std::lround(property(s,i)*params[i].scale) == tick) return;
        property(s,i) = static_cast<float>(tick) / params[i].scale;
        if (i == 1) {
            s.mat.sag = std::min(s.mat.sag, s.mat.thickness);
            syncTrack(GetDlgItem(window, Slider+2));
        }
        InvalidateRect(child, nullptr, FALSE);
        RECT r = box(286, firstSliderY+i*rowHeight, 65, (i == 1 ? 2 : 1)*rowHeight);
        InvalidateRect(window, &r, FALSE);
        notify();
    }
    void moveSlider(int pointerX) {
        auto t = track(sliding);
        int tick = t.value(pointerX-grabOffset);
        if (tick == t.tick || pointerX-grabOffset == t.thumb()) return;
        SendMessageW(sliding, TBM_SETPOS, FALSE, tick);
        applySlider(sliding);
    }
    void endSlider(bool cancel) {
        HWND child = std::exchange(sliding, nullptr);
        if (!child) return;
        if (GetCapture() == child) ReleaseCapture();
        if (cancel) {
            int index = GetDlgCtrlID(child)-Slider;
            property(*settings, index) = property(beforeDrag, index);
            if (index == 1) settings->mat.sag = beforeDrag.mat.sag;
            sync();
            notify();
        }
        InvalidateRect(child, nullptr, FALSE);
    }
    void click(int id) {
        auto& s = *settings;
        if (id == Exit) { PostMessageW(owner, WM_CLOSE, 0, 0); return; }
        if (id == Image) { notify(1); return; }
        if (id == Capture) {
            if (s.scene == 7) s.scene = 6;
            else {
                if (MessageBoxW(window,
                    L"启用屏幕采集以测试实时折射？\n\n只在主动开启时采集当前屏幕，不保存，可能影响截图。"
                    L"采集期间也会看到其他应用的内容。\n\n点击「停止屏幕采集」或切换背景即可停止。",
                    L"LumaTiles · 屏幕采集实验", MB_ICONINFORMATION | MB_YESNO | MB_DEFBUTTON2) != IDYES) return;
                s.scene = 7;
            }
        } else if (id >= Scene && id < Shape) s.scene = id-Scene;
        else if (id >= Shape && id < Preset) s.shape = id-Shape;
        else if (id >= Preset && id < View) s.applyPreset(id-Preset);
        else if (id >= View && id < Reset) s.view = id-View;
        else if (id == Refraction) s.refraction = !s.refraction;
        else if (id == Dispersion) s.dispersion = !s.dispersion;
        else if (id == Adaptive) s.mat.adaptive = !s.mat.adaptive;
        else if (id == Hold) s.hold = !s.hold;
        else if (id == Reset) s = Settings{};
        else return;
        sync();
        notify();
    }

    void paint() {
        PAINTSTRUCT ps{};
        HDC dest = BeginPaint(window, &ps);
        buffered(dest, ps.rcPaint, [&](HDC dc) {
            fill(dc, ps.rcPaint, colors.bg);
            label(dc, box(16,9,212,29), heading, colors.ink, L"背景来源");
            label(dc, box(16,114,332,36), hint, colors.subtle, message.c_str(), DT_WORDBREAK);
            label(dc, box(16,154,60,29), body, colors.subtle, L"外形");
            label(dc, box(16,189,60,29), body, colors.subtle, L"预设");
            label(dc, box(16,224,60,29), body, colors.subtle, L"视图");
            fill(dc, box(16,263,332,1), colors.rule);
            label(dc, box(16,269,212,29), heading, colors.ink, L"材质与响应");
            for (int i = 0; i < numParams; ++i) {
                int y = firstSliderY + i*rowHeight;
                wchar_t value[32]{};
                swprintf_s(value, params[i].format, static_cast<double>(property(*settings,i)));
                label(dc, box(16,y,72,rowHeight), body, colors.ink, params[i].label);
                label(dc, box(287,y,61,rowHeight), number, colors.subtle, value, DT_RIGHT);
            }
            fill(dc, box(16,612,332,1), colors.rule);
            label(dc, box(16,622,238,29), hint, colors.subtle, L"在玻璃上右键或按 F1 打开此面板");
        });
        EndPaint(window, &ps);
    }
    void drawButton(const DRAWITEMSTRUCT& item) const {
        auto r = item.rcItem;
        auto id = static_cast<int>(item.CtlID);
        bool on = selected(id), highlight = hot == item.hwndItem;
        auto bg = on ? (id == Capture ? colors.stop : highlight ? colors.active : colors.accent)
                     : (highlight ? colors.hover : colors.bed);
        auto fg = on ? colors.on : colors.ink;
        if (item.itemState & ODS_SELECTED) { bg = colors.active; fg = colors.on; }
        wchar_t text[48]{};
        GetWindowTextW(item.hwndItem, text, static_cast<int>(std::size(text)));
        buffered(item.hDC, r, [&](HDC dc) {
            fill(dc, r, colors.bg);
            rounded(dc, r, px(6), bg);
            label(dc, r, body, fg, text, DT_CENTER);
            if (item.itemState & ODS_FOCUS) {
                InflateRect(&r, -px(3), -px(3));
                DrawFocusRect(dc, &r);
            }
        });
    }
    void drawTrack(HWND control, HDC dest) const {
        RECT r{};
        GetClientRect(control, &r);
        auto t = track(control);
        int cx = t.thumb(), cy = r.bottom / 2;
        auto dot = [=](int radius) -> RECT { return {cx-radius,cy-radius,cx+radius,cy+radius}; };
        buffered(dest, r, [&](HDC dc) {
            fill(dc, r, colors.bg);
            int h = px(2), size = px(8);
            rounded(dc, {t.left,cy-h,t.right,cy+h}, h, colors.rail);
            rounded(dc, {t.left,cy-h,cx,cy+h}, h, colors.accent);
            rounded(dc, dot(size), size, colors.rail);
            rounded(dc, dot(size-1), size-1, colors.bg);
            int radius = px(GetCapture() == control ? 4 : hot == control ? 6 : 5);
            rounded(dc, dot(radius), radius, colors.accent);
            if (GetFocus() == control && !(SendMessageW(control, WM_QUERYUISTATE, 0, 0)&UISF_HIDEFOCUS)) {
                InflateRect(&r, -1, -px(2));
                DrawFocusRect(dc, &r);
            }
        });
    }
    void wheel(WPARAM wp) {
        scrollTo(scroll-MulDiv(GET_WHEEL_DELTA_WPARAM(wp), px(54), WHEEL_DELTA));
    }
    static LRESULT CALLBACK childProc(HWND child, UINT msg, WPARAM wp, LPARAM lp,
                                     UINT_PTR, DWORD_PTR data) {
        auto& p = *reinterpret_cast<Impl*>(data);
        bool slider = GetDlgCtrlID(child) >= Slider;
        switch (msg) {
        case WM_MOUSEMOVE:
            if (p.sliding == child) {
                p.moveSlider(static_cast<short>(LOWORD(lp)));
                return 0;
            }
            if (child != p.hot) {
                if (p.hot) InvalidateRect(p.hot, nullptr, FALSE);
                p.hot = child;
                TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, child, 0};
                TrackMouseEvent(&t);
                InvalidateRect(child, nullptr, FALSE);
            }
            break;
        case WM_MOUSELEAVE:
            if (p.hot == child) p.hot = nullptr;
            InvalidateRect(child, nullptr, FALSE);
            break;
        case WM_MOUSEWHEEL:
            if (p.sliding) return 0;
            if (p.maxScroll) { p.wheel(wp); return 0; }
            if (GetFocus() != child) return 0;
            break;
        case WM_SETFOCUS:
            p.reveal(child);
            break;
        case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:
            if (slider) {
                SetFocus(child);
                SetCapture(child);
                if (GetCapture() != child) return 0;
                p.sliding = child;
                p.beforeDrag = *p.settings;
                int x = static_cast<short>(LOWORD(lp));
                int delta = x - p.track(child).thumb();
                p.grabOffset = std::abs(delta) <= p.px(8) ? delta : 0;
                p.moveSlider(x);
                InvalidateRect(child, nullptr, FALSE);
                return 0;
            }
            break;
        case WM_LBUTTONUP:
            if (p.sliding == child) {
                p.moveSlider(static_cast<short>(LOWORD(lp)));
                p.endSlider(false);
                return 0;
            }
            break;
        case WM_CANCELMODE: case WM_CAPTURECHANGED: case WM_KILLFOCUS:
            if (p.sliding == child) p.endSlider(true);
            break;
        case WM_KEYDOWN:
            if (wp == VK_TAB) {
                SendMessageW(p.window, WM_CHANGEUISTATE, MAKEWPARAM(UIS_CLEAR, UISF_HIDEFOCUS), 0);
                SetFocus(GetNextDlgTabItem(p.window, child, GetKeyState(VK_SHIFT)<0));
                return 0;
            }
            if (wp == VK_ESCAPE) {
                if (p.sliding == child) p.endSlider(true);
                else if (!(lp & (1L<<30))) SendMessageW(p.window, WM_CLOSE, 0, 0);
                return 0;
            }
            if (wp == VK_RETURN && !slider) {
                if (!(lp & (1L<<30))) SendMessageW(child, BM_CLICK, 0, 0);
                return 0;
            }
            break;
        }
        return DefSubclassProc(child, msg, wp, lp);
    }
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_CLOSE: ShowWindow(window, settings->scene>=6?SW_MINIMIZE:SW_HIDE); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: paint(); return 0;
        case WM_DRAWITEM: drawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lp)); return TRUE;
        case WM_NOTIFY: {
            auto n = reinterpret_cast<NMHDR*>(lp);
            if (n->code == NM_CUSTOMDRAW && n->idFrom >= Slider) {
                auto cd = reinterpret_cast<NMCUSTOMDRAW*>(lp);
                if (cd->dwDrawStage == CDDS_PREPAINT) {
                    drawTrack(n->hwndFrom, cd->hdc);
                    return CDRF_SKIPDEFAULT;
                }
            }
            break;
        }
        case WM_COMMAND:
            if (HIWORD(wp) == BN_CLICKED && lp) click(LOWORD(wp));
            return 0;
        case WM_HSCROLL: if (lp) applySlider(reinterpret_cast<HWND>(lp)); return 0;
        case WM_MOUSEWHEEL: wheel(wp); return 0;
        case WM_VSCROLL: {
            SCROLLINFO si{sizeof(si), SIF_ALL};
            GetScrollInfo(window, SB_VERT, &si);
            switch (LOWORD(wp)) {
            case SB_TOP: scrollTo(0); break;
            case SB_BOTTOM: scrollTo(maxScroll); break;
            case SB_LINEUP: scrollTo(scroll-px(rowHeight)); break;
            case SB_LINEDOWN: scrollTo(scroll+px(rowHeight)); break;
            case SB_PAGEUP: scrollTo(scroll-static_cast<int>(si.nPage)); break;
            case SB_PAGEDOWN: scrollTo(scroll+static_cast<int>(si.nPage)); break;
            case SB_THUMBTRACK: case SB_THUMBPOSITION: scrollTo(si.nTrackPos); break;
            }
            return 0;
        }
        case WM_SIZE: if (wp != SIZE_MINIMIZED) arrange(); return 0;
        case WM_DPICHANGED:
            dpi = HIWORD(wp);
            fonts();
            fit(*reinterpret_cast<RECT*>(lp));
            return 0;
        case WM_SETTINGCHANGE: case WM_SYSCOLORCHANGE: case WM_DISPLAYCHANGE: {
            colors.refresh();
            RECT r{};
            GetWindowRect(window, &r);
            fit(r);
            return 0;
        }
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) { SendMessageW(window, WM_CLOSE, 0, 0); return 0; }
            if (wp == VK_TAB) { SetFocus(GetNextDlgTabItem(window, nullptr, FALSE)); return 0; }
            break;
        }
        return DefWindowProcW(window, msg, wp, lp);
    }
    static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto p = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            p = static_cast<Impl*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            p->window = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(p));
        }
        if (!p) return DefWindowProcW(hwnd, msg, wp, lp);
        auto result = p->handle(msg, wp, lp);
        if (msg == WM_NCDESTROY) p->window = nullptr;
        return result;
    }
};

Panel::Panel() : impl_(std::make_unique<Impl>()) {}
Panel::~Panel() = default;
HWND Panel::hwnd() const { return impl_->window; }
void Panel::sync() { impl_->sync(); }
void Panel::status(const std::wstring& text) {
    if (impl_->message == text) return;
    impl_->message = text;
    RECT r = impl_->box(16,114,332,36);
    if (hwnd()) InvalidateRect(hwnd(), &r, FALSE);
}

bool Panel::create(HWND owner, Settings& settings, UINT changeMessage) {
    auto& p = *impl_;
    p.owner = owner;
    p.settings = &settings;
    p.change = changeMessage;
    p.dpi = GetDpiForWindow(owner);
    Gdiplus::GdiplusStartupInput startup;
    if (Gdiplus::GdiplusStartup(&p.graphics, &startup, nullptr) != Gdiplus::Ok) return false;
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
    if (!InitCommonControlsEx(&icc)) return false;
    WNDCLASSW wc{};
    wc.lpfnWndProc = Impl::proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"LumaTiles.MaterialPanel";
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    RECT anchor{};
    GetWindowRect(owner, &anchor);
    auto r = p.bounds(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), anchor.left, anchor.top);
    if (!CreateWindowExW(toolStyle, wc.lpszClassName, L"LumaTiles  ·  材质实验室", windowStyle,
        r.left, r.top, r.right-r.left, r.bottom-r.top, nullptr, nullptr, wc.hInstance, &p)) return false;
    p.dpi = GetDpiForWindow(p.window);
    p.fonts();
    p.colors.refresh();
    if (!p.controls()) return false;
    p.arrange();
    p.sync();
    return true;
}
} // namespace luma

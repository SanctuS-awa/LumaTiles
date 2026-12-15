#include "Edge.h"

#include <cstdio>
#include <cstring>
#include <shellscalingapi.h>

using namespace luma::edge;
namespace {
int checks = 0, failures = 0;
void check(bool ok, const char* description) {
    ++checks;
    if (ok) return;
    ++failures;
    std::fprintf(stderr, "FAIL %s\n", description);
}

void geometry() {
    const RECT screen{0, 0, 1920, 1080};
    Surface normal{screen, {0, 0, 1920, 1032}, {728, 952, 1192, 1020}, 96, false};
    check(normal.hit({960, 1031}, false), "normal taskbar: work edge");
    check(!normal.hit({960, 1032}, false), "normal taskbar: taskbar click");
    check(!normal.hit({960, 1027}, false), "4 DIP height");
    check(!normal.hit({727, 1031}, false), "left of center band");
    check(normal.nearby({960, 1027}), "short path between panel and band");
    check(!normal.nearby({960, 1035}), "taskbar is outside panel path");
    check(overlaps(normal.panel, {1191, 700, 1500, 1000}), "partial coverage");
    check(!contains({1191, 700, 1500, 1000}, normal.panel), "partial cover keeps visible pixels");
    check(!overlaps(normal.panel, {1192, 700, 1500, 1000}), "adjacent window");
    check(overlaps(normal.panel, screen), "complete coverage");
    check(contains(screen, normal.panel), "single window contains panel");

    Surface hidden{screen, screen, normal.panel, 96, true};
    check(!hidden.hit({960, 1079}, false), "auto-hide: shell physical edge");
    check(!hidden.hit({960, 1032}, false), "auto-hide: reserve 64 DIP");
    check(hidden.hit({960, 1015}, false), "auto-hide: inset trigger");
    check(!hidden.hit({960, 1015}, true), "stacked monitor seam");

    const RECT left{-2560, -360, 0, 1080};
    Surface other{left, {-2560, -360, 0, 1008}, {-1628, 888, -932, 990}, 144, false};
    check(other.hit({-1280, 1002}, false), "negative coordinates at 150%");
    check(!other.hit({-1280, 1001}, false), "scaled 6 px height");
    check(!other.hit({960, 1005}, false), "wrong monitor");
    check(!other.hit({-1280, 1005}, true), "lower display covers this column");
    check(other.hit({-1200, 1005}, false), "unshared column still usable");
    check(coversScreen(screen, screen, screen, false), "borderless fullscreen");
    check(!coversScreen(screen, normal.work, normal.work, false), "ordinary maximize");
    check(!coversScreen(screen, screen, screen, true), "captioned maximize with auto-hide");
    check(!coversScreen(screen, screen, {0, 36, 1920, 1080}, false), "visible non-client chrome");
    check(!coversScreen(screen, left, left, false), "fullscreen on a different display");
    normal.followPanel=true;
    normal.panel={12,400,200,468};
    check(normal.hit({2,435},false) && !normal.hit({2,435},true), "left edge and seam");
    normal.panel={1712,400,1908,468};
    check(normal.hit({1919,435},false), "right edge");
    normal.panel={240,12,500,80};
    check(normal.hit({300,1},false) && !normal.hit({960,1},false), "top projection");
    check(coversScreen(left, left, left, false), "fullscreen on target display");
}

void gestures() {
    Intent intent;
    auto step = [&](ULONGLONG time, bool hot, int x = 960, bool nearPanel = false,
                    bool dragging = false, bool busy = false) {
        intent.observe({x, 1031}, hot, nearPanel, dragging, busy, 96, time);
    };
    step(0, true);
    step(100, false);
    check(!intent.raised() && !intent.deadline(), "pass through to taskbar before dwell");
    step(200, true);
    step(320, true, 1024);
    check(intent.deadline() == 460, "horizontal motion restarts dwell");
    step(459, true, 1026);
    check(!intent.raised(), "insufficient dwell");
    step(460, true, 1026);
    check(intent.raised() && !intent.deadline(), "stable 140 ms dwell");
    step(500, false, 960, true);
    check(intent.raised() && !intent.deadline(), "short path holds panel");
    step(510, false);
    step(729, false);
    check(intent.raised() && intent.deadline() == 730, "leave grace period");
    step(730, true);
    check(intent.raised() && !intent.deadline(), "return cancels leave");
    step(800, false);
    step(900, false, 960, false, true, true);
    check(intent.raised() && !intent.deadline(), "own drag or menu keeps panel up");
    step(1000, false);
    step(1220, false);
    check(!intent.raised() && !intent.deadline(), "leave after 220 ms");
    step(1300, true, 960, false, true);
    step(1560, true);
    check(!intent.raised() && !intent.deadline(), "external drop does not open panel");
    step(1600, false);
    step(1610, true);
    intent.reset(true);
    step(1900, true);
    check(!intent.raised() && !intent.deadline(), "fullscreen cancels dwell until exit");
    step(1910, false);
    step(1920, true);
    step(2060, true);
    check(intent.raised(), "fresh entry after fullscreen");
    intent.reveal(2200);
    step(5000,false);
    check(intent.raised(), "explicit request time to reach Dock");
    step(5700,false);
    check(!intent.raised(), "explicit request expires");
    intent.reset(true);
    check(!intent.raised(), "fullscreen takes priority over raised state");
}

BOOL CALLBACK probe(HMONITOR monitor, HDC, LPRECT rect, LPARAM count) {
    ++*reinterpret_cast<int*>(count);
    UINT dpi = 96, yDpi = 96;
    GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpi, &yDpi);
    Surface s;
    if (!querySurface(monitor, *rect, dpi, s)) {
        check(false, "read monitor work area");
        return TRUE;
    }
    const auto b = s.band();
    LONG blocked = 0;
    for (LONG x = b.left; x < b.right; ++x)
        if (MonitorFromPoint({x, s.screen.bottom}, MONITOR_DEFAULTTONULL)) ++blocked;
    std::printf("screen=[%ld,%ld,%ld,%ld] work=[%ld,%ld,%ld,%ld] dpi=%u "
                "bottom-auto-hide=%d band=[%ld,%ld,%ld,%ld] blocked-columns=%ld\n",
                s.screen.left, s.screen.top, s.screen.right, s.screen.bottom,
                s.work.left, s.work.top, s.work.right, s.work.bottom,
                s.dpi, s.autoHide, b.left, b.top, b.right, b.bottom, blocked);
    check(b.bottom <= s.work.bottom && b.top >= s.work.top, "live band in work area");
    return TRUE;
}
} // namespace

int main(int argc, char** argv) {
    geometry();
    gestures();
    if (argc > 1 && std::strcmp(argv[1], "--probe") == 0) {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        int count = 0;
        check(EnumDisplayMonitors(nullptr, nullptr, probe, reinterpret_cast<LPARAM>(&count))
              && count > 0, "enumerate live displays");
    }
    std::printf("edge: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

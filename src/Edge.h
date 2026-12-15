#pragma once

#include <windows.h>

namespace luma {

// The policy operates on physical screen coordinates. It can be replayed
// without registering an input device or creating a window.
namespace edge {
struct Surface {
    RECT screen{}, work{}, panel{};
    UINT dpi = 96;
    bool autoHide = false;
    bool followPanel = false;

    enum Side { Bottom, Top, Left, Right };
    Side side() const;
    RECT band() const;
    bool hit(POINT p, bool seam) const;
    bool nearby(POINT p) const;
};

bool querySurface(HMONITOR monitor, RECT panel, UINT dpi, Surface& out, bool followPanel=false);
bool overlaps(RECT panel, RECT frame);
bool contains(RECT frame, RECT area);
bool coversScreen(RECT screen, RECT frame, RECT client, bool maximizedWithCaption);

class Intent {
public:
    bool raised() const { return phase_ == Up || phase_ == Leaving; }
    ULONGLONG deadline() const { return deadline_; }
    void reset(bool requireExit);
    void reveal(ULONGLONG now);
    void observe(POINT p, bool hot, bool nearPanel, bool buttons, bool busy,
                 UINT dpi, ULONGLONG now);

private:
    enum Phase { Idle, Dwelling, Up, Leaving } phase_ = Idle;
    ULONGLONG deadline_ = 0;
    POINT anchor_{};
    bool requireExit_ = false;
};
} // namespace edge

// Single floating HWND, all calls on its owning thread. The host alone owns
// Z order and activation, and must still call DefWindowProc for WM_INPUT.
class Edge {
public:
    Edge() = default;
    ~Edge() { stop(); }
    Edge(const Edge&) = delete;
    Edge& operator=(const Edge&) = delete;
    bool start(HWND hwnd, int insetDip = 0, bool followPanel = false);
    void stop();
    bool message(UINT msg, WPARAM wp, LPARAM lp);
    bool raised() const { return intent_.raised(); }
    bool fullscreen() const { return fullscreen_; }
    bool covered() const { return covered_; }
    bool fullyCovered() const { return fullyCovered_; }
    bool listening() const { return raw_; }
    bool online() const { return hwnd_!=nullptr; }
    RECT trigger() const { return surface_.band(); }
    edge::Surface::Side side() const { return surface_.side(); }
    void reveal();
    void setBusy(bool busy);

private:
    static void CALLBACK onEvent(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
    void scheduleCheck();
    void refresh();
    void sample();
    void syncTimer();
    bool listen(bool enable);
    bool hit(POINT p) const;

    HWND hwnd_{};
    HMONITOR monitor_{};
    int insetDip_{};
    bool followPanel_{};
    HWINEVENTHOOK hooks_[6]{};
    edge::Surface surface_;
    edge::Intent intent_;
    ULONGLONG armed_{};
    bool fullscreen_{}, covered_{}, fullyCovered_{}, busy_{}, raw_{};
    bool pendingCheck_{}, pendingInput_{}, posted_{}, dirty_{};
};
} // namespace luma

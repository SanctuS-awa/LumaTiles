#pragma once
#include "Backdrop.h"
#include "WallpaperDelta.h"
#include "widgets/Widgets.h"
#include <condition_variable>
#include <mutex>
#include <thread>

namespace dock {
// Single-flight mailbox. The worker owns the DIB, and does not touch it
// between publication and the UI's release. No per-frame image copy or queue.
class WallpaperFeed {
public:
    static constexpr UINT ready=WM_APP+55;
    struct Request {
        HMONITOR monitor{};
        HWND source{};
        unsigned generation{};
        std::array<RECT,1+widgets::cardCount> areas{};
    };
    struct Result {
        Request request{};
        const luma::WallpaperFrame* frame{};
        WallpaperDelta delta;
        unsigned elapsed{};
    };
    bool request(HWND host,const Request& job);
    bool take(Result& result);
    void release();
    void stop();
    ~WallpaperFeed(){stop();}
private:
    enum class State { Idle, Requested, Ready, InUse, Stopping };
    std::thread worker;
    std::mutex gate;
    std::condition_variable signal;
    State state=State::Idle;
    Request current;
    Result output;
    void run(HWND host);
};
}

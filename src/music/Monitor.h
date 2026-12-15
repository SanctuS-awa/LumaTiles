#pragma once
#include "Model.h"
#include <string_view>
#include <functional>

namespace luma {
enum class Command { Toggle, Previous, Next };

// The UI only reads cached state. All SMTC requests run on a worker apartment.
class Monitor {
public:
    Monitor();
    ~Monitor();
    Monitor(const Monitor&) = delete;
    Monitor& operator=(const Monitor&) = delete;
    void start(bool neteaseOnly = true, bool syntheticOnly = false,
               std::function<void()> notify = {});
    void setNeteaseOnly(bool);
    void showMeter(bool visible);
    Track snapshot();
    std::wstring status();
    void command(Command);
    void seek(int64_t milliseconds);
    void stop();
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

namespace monitor_detail {
bool isNetease(std::wstring_view app);

struct Report {
    int64_t position = 0, duration = 0, updated = 0; // ms, UTC for updated
};
struct Clock {
    Report previous;
    int64_t anchor = 0, tick = 0, duration = 0;
    int64_t lastMovement = 0, ignoreBefore = 0;
    double rate = 0;
    bool estimated = true;
    bool repeated = false, audioHold = false;
    int64_t silentSince = -1, silentPosition = 0, lastValidLevel = 0;
    bool buffering() const { return repeated || audioHold; }
    // Hold the visible syllable during debounce. A tiny gap can then recover
    // without an incorrect line change followed by a backwards scroll.
    int64_t displayedAt(int64_t now) const { return silentSince >= 0 ? silentPosition : at(now); }
    void output(float peak, int64_t now);
    int64_t at(int64_t now) const;
    void seek(int64_t target, int64_t now, int64_t utc);
    void sync(Report sample, bool songChanged, double playbackRate,
              int64_t now, int64_t utc);
};
}
}

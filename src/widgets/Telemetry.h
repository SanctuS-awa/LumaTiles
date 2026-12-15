#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>

namespace widgets {
struct LoadSample {
    // An absent counter is distinct from an idle engine.
    int cpu=-1,memory=-1,gpu=-1;
    bool operator==(const LoadSample&) const = default;
};
struct PowerSample {
    enum class Source { Unknown, Battery, Outlet };
    enum class Presence { Unknown, Absent, Present };
    Source source=Source::Unknown;
    Presence presence=Presence::Unknown;
    int percent=-1;
    int remainingMinutes=-1;
    bool charging=false,saver=false;
    bool operator==(const PowerSample&) const = default;
};
struct TelemetryView {
    std::array<LoadSample,30> history{};
    std::uint64_t usedBytes=0,totalBytes=0;
    PowerSample battery;
    const LoadSample& load() const { return history.back(); }
    bool operator==(const TelemetryView&) const = default;
};

// One sampler for all visible instances. No self-scheduling timer: sample
// from the desktop host, and pass false for widgets that are off screen.
class Telemetry {
public:
    Telemetry();
    ~Telemetry();
    Telemetry(const Telemetry&) = delete;
    Telemetry& operator=(const Telemetry&) = delete;
    void sample(bool system,bool battery);
    void stop();
    const TelemetryView& view() const { return current; }
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    TelemetryView current;
};

namespace telemetry_detail {
struct Times {std::uint64_t idle,kernel,user;};
struct Engine {std::wstring_view instance;double value;};
int busyPercent(Times before,Times now);
int gpuPercent(std::span<const Engine> engines);
PowerSample power(unsigned line,unsigned flags,unsigned percent,unsigned seconds,bool saver);
}
} // namespace widgets

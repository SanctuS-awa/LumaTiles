#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string_view>

namespace luma {
// One caller per instance. Negative means no usable NetEase output level.
class Level {
public:
    Level();
    ~Level();
    float sample(bool active);
private:
    struct Worker;
    std::unique_ptr<Worker> worker;
};

namespace level_detail {
// The last five output peaks relative to the recent passage, oldest first.
// Display normalization is independent of the silence detector.
struct Meter {
    std::array<float,5> levels{};
    int64_t last=0,lastSignal=0;
    float centerDb=0,spreadDb=1.5f;
    void push(float peak,int64_t now);
};
bool playerPath(std::wstring_view path);
float normalized(float peak);
}
}

#include "Level.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <algorithm>
#include <cmath>
#include <limits>
#include <thread>
#include <chrono>

using namespace luma::level_detail;

int main() {
    assert(playerPath(LR"(C:\Apps\NetEase\CloudMusic.EXE)"));
    assert(playerPath(L"cloudmusic3.exe"));
    assert(playerPath(L"网易云音乐.exe"));
    assert(!playerPath(L"music.exe"));
    assert(!playerPath(L"fake-cloudmusic.exe"));
    assert(!playerPath(L"cloudmusic.exe/other.exe"));
    assert(!playerPath(L""));
    assert(normalized(.56f) == .56f && normalized(0.f) == 0.f);
    assert(normalized(-1.f) < 0.f && normalized(1.9f) == 1.f);
    assert(normalized(std::numeric_limits<float>::quiet_NaN()) < 0.f);
    assert(normalized(std::numeric_limits<float>::infinity()) < 0.f);
    Meter meter;
    meter.push(1.f,1000);
    float first=meter.levels.back();
    assert(first>.75f && first<=1.f && meter.levels[3]==0);
    meter.push(.25f,1005);
    assert(meter.levels.back()==first);
    meter.push(.04f,1045);
    assert(meter.levels[3]==first && meter.levels.back()<first);
    const auto quiet=Meter{}.levels;
    meter.push(-1.f,1090);
    assert(meter.levels==quiet);
    meter.push(.01f,2000);
    assert(meter.levels.back()>0);
    meter.push(0.f,2400);
    assert(meter.levels==quiet);
    // A one dB fluctuation each side of the mean should remain readable
    // above the noise floor at both small and near-full mixer gains.
    for(const float gain : {.001f,.01f,.86f}){
        Meter passage;
        int64_t now=1000;
        for(int i=0;i<80;++i){
            now+=45;
            passage.push(gain*(i%2?1.122f:.891f),now);
        }
        const auto [low,high]=std::minmax_element(passage.levels.begin(),passage.levels.end());
        assert(*low>0 && *high<1 && *high-*low>.24f);
        // Even a mastered passage with only +/- 0.25 dB of actual
        // variation should use at least a quarter of the available height.
        for(int i=0;i<100;++i)
            passage.push(gain*(i%2?1.0292f:.9716f),now+=45);
        const auto [lo,hi]=std::minmax_element(passage.levels.begin(),passage.levels.end());
        assert(*hi-*lo>.25f);
        // The display must stabilize when the real signal is constant.
        for(int i=0;i<120;++i)passage.push(gain,now+=45);
        const auto steady=passage.levels;
        assert(std::all_of(steady.begin(),steady.end(),[&](float x){
            return x>.32f && x<.7f && std::abs(x-steady.back())<.02f;
        }));
        passage.push(gain*.2f,now+=45);
        assert(passage.levels.back()<steady.back()-.2f);
        passage.push(gain,now+=45);
        assert(passage.levels.back()>passage.levels[3]+.2f);
        passage.push(0.f,now+=45);
        passage.push(0.f,now+=45);
        assert(passage.levels==quiet);
        passage.push(.000001f,now+=45);
        assert(passage.levels==quiet);
    }
    luma::Level level;
    assert(level.sample(false) < 0.f);
    for (int i = 0; i < 2; ++i) {
        assert(level.sample(true) < 0.f);
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        float read = level.sample(true);
        assert(read == -1.f || (read >= 0.f && read <= 1.f));
        assert(level.sample(false) < 0.f);
        assert(level.sample(false) < 0.f);
    }
}

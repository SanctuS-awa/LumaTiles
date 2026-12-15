#ifdef NDEBUG
#undef NDEBUG
#endif
#include "Monitor.h"
#include <cassert>
#include <chrono>
#include <iostream>
#include <thread>

using namespace luma;
using namespace luma::monitor_detail;

int main() {
    assert(isNetease(L"NetEase.CloudMusic"));
    assert(isNetease(L"1F8B0F94.122165AE053F_j2p0p5q0044a6!App"));
    assert(isNetease(L"NetEase Cloud Music"));
    assert(isNetease(L"cloudmusic.exe"));
    assert(isNetease(L"C:\\Apps\\CloudMusic\\cloudmusic.exe"));
    assert(isNetease(L"网易云音乐"));
    assert(!isNetease(L"Spotify"));
    assert(!isNetease(L"1F8B0F94.another_package!App"));
    assert(!isNetease(L"LumaMusic.QA.Synthetic"));
    assert(!isNetease(L""));

    Clock clock;
    constexpr int64_t utc = 1000000000;
    Report known{32000, 180000, utc};
    clock.sync(known, true, 1.0, 0, utc+500);
    assert(!clock.estimated && clock.at(1000) == 33500);
    // SMTC can repeat a prior update on pause, then resume at a different speed.
    clock.sync(known, false, 0, 1500, utc+2000);
    assert(clock.at(9000) == 34000);
    clock.sync(known, false, 1.5, 9000, utc+9500);
    assert(clock.at(10000) == 35500);
    // Explicit seek, then end time clamping.
    clock.sync({1200, 180000, utc+10480}, false, 1, 10000, utc+10500);
    assert(clock.at(10000) == 1220 && clock.at(200000) == 180000);

    // A new title arrives before its timeline. Do not reuse the old position.
    clock.sync({1200, 180000, utc+10480}, true, 1, 11000, utc+11500);
    assert(clock.estimated && clock.at(11000) == 0);
    clock.sync({1200, 180000, utc+10480}, false, 1, 11500, utc+12000);
    assert(clock.duration == 0);
    clock.sync({}, false, 1, 12000, utc+12500);
    assert(clock.estimated && clock.at(13000) == 2000);
    clock.sync({2200, 150000, utc+13500}, false, 1, 13000, utc+13500);
    assert(!clock.estimated && clock.at(13100) == 2300 && clock.duration == 150000);

    Clock fallback;
    fallback.sync({}, true, 1, 1000, utc);
    fallback.sync({}, false, 0, 2000, utc+1000);
    fallback.sync({}, false, 1, 8000, utc+7000);
    assert(fallback.estimated && fallback.at(8500) == 1500);
    fallback.sync({20000, 220000, utc-3600000}, true, 1, 10000, utc+9000);
    assert(fallback.estimated && fallback.at(11000) == 21000);
    fallback.sync({0, 220000, utc}, true, 1, 12000, utc+95000);
    assert(fallback.estimated && fallback.at(13000) == 96000);

    Clock frozen;
    for(int i=0; i<18; ++i)
        frozen.sync({0, 180000, utc+1000*i}, i==0, 1, 1000*i, utc+1000*i);
    assert(frozen.estimated && frozen.at(18000)==18000);
    frozen.sync({77000, 180000, utc+18000}, false, 1, 18000, utc+18000);
    assert(!frozen.estimated && frozen.at(18200)==77200);
    // A delayed report from before the seek cannot undo the seek.
    frozen.seek(31000, 19000, utc+19000);
    frozen.sync({77999, 180000, utc+18999}, false, 1, 19200, utc+19200);
    assert(frozen.estimated && frozen.at(19300)==31300);
    frozen.sync({31400, 180000, utc+19400}, false, 1, 19400, utc+19400);
    assert(!frozen.estimated && frozen.at(19500)==31500);
    frozen.sync({78000, 180000, utc+19000}, false, 1, 19500, utc+19500);
    assert(frozen.at(19500)==31500);
    // A silent timeline while paused must not add the pause to our estimate.
    frozen.sync({}, false, 0, 20000, utc+20000);
    frozen.sync({}, false, 1, 41000, utc+41000);
    assert(frozen.estimated && frozen.at(42000)==33000);
    frozen.seek(999999, 42500, utc+42500);
    assert(frozen.at(42600)==180000);
    frozen.seek(-50, 43000, utc+43000);
    assert(frozen.at(43000)==0);

    Clock incomplete;
    incomplete.sync({25000, 0, utc}, true, 1, 0, utc);
    incomplete.sync({25000, 202000, utc}, false, 1, 1000, utc+1000);
    assert(incomplete.at(1000)==26000 && incomplete.duration==202000);
    incomplete.sync({0, 0, 0}, true, 1, 4000, utc+4000);
    assert(incomplete.estimated && incomplete.at(4500)==500 && incomplete.duration==0);

    // Playing with actual updates that repeat the same nonzero position.
    Clock stalled;
    stalled.sync({3700,90000,utc},true,1,0,utc);
    stalled.sync({4600,90000,utc+900},false,1,900,utc+900);
    stalled.sync({4600,90000,utc+1050},false,1,1050,utc+1050);
    assert(stalled.buffering() && stalled.at(4000)==4600);
    stalled.sync({4600,90000,utc+1050},false,1,1950,utc+1950);
    assert(stalled.buffering() && stalled.at(2150)==4600);
    stalled.sync({4690,90000,utc+2200},false,1,2200,utc+2200);
    assert(!stalled.buffering() && stalled.at(2600)==5090);
    stalled.sync({4690,90000,utc+2640},false,1,2640,utc+2640);
    stalled.seek(18000,2900,utc+2900);
    assert(!stalled.buffering() && stalled.at(3000)==18100);
    stalled.sync({4690,90000,utc+2650},false,1,3100,utc+3100);
    assert(stalled.at(3100)==18200);

    // No SMTC position: only persistent zero output freezes the estimate.
    Clock stream;
    stream.sync({},true,1,0,utc);
    stream.output(.02f,4400);
    stream.output(0,4500);
    assert(stream.displayedAt(4590)==4500);
    stream.output(.000001f,4600);
    assert(!stream.buffering() && stream.displayedAt(4600)==4600);
    stream.output(0,4700);
    stream.output(0,4850);
    assert(stream.buffering() && stream.at(6100)==4700);
    stream.sync({},false,1,6200,utc+6200);
    stream.output(0,6300);
    stream.output(-1,6400);
    assert(stream.buffering() && stream.at(6700)==4700);
    stream.output(.1f,6700);
    assert(!stream.buffering() && stream.at(7000)==5000);
    stream.output(0,7200);
    stream.output(0,7400);
    stream.sync({},false,0,8000,utc+8000);
    assert(!stream.buffering() && stream.at(9000)==5200);
    stream.sync({},false,1,9000,utc+9000);
    stream.output(0,9100);
    stream.output(0,9300);
    assert(stream.buffering());
    stream.sync({25000,90000,utc+9500},false,1,9500,utc+9500);
    stream.output(0,9600);
    stream.output(0,10100);
    assert(!stream.buffering() && stream.at(10500)==26000);
    stream.sync({},true,1,11000,utc+11000);
    stream.output(0,11100);
    stream.output(0,11300);
    stream.output(-1,12100);
    assert(!stream.buffering() && stream.at(12200)==200);

    // NetEase can leave the SMTC timeline empty for the entire song. Mirror
    // the worker cadence, including two interruptions across line boundaries.
    Clock noTimeline;
    for(int ms=0;ms<9000;ms+=45){
        if(ms%900==0)noTimeline.sync({},ms==0,1.,ms,utc+ms);
        bool silence=(ms>=4815&&ms<6435)||(ms>=7515&&ms<7785);
        noTimeline.output(silence?0.f:.01f,ms);
        if(ms>=4815&&ms<6435)assert(noTimeline.displayedAt(ms)==4815);
        if(ms>=6435&&ms<7515)assert(noTimeline.displayedAt(ms)==ms-1620);
        if(ms>=7785)assert(noTimeline.displayedAt(ms)==ms-1890);
    }
    noTimeline.sync({},true,1,9000,utc+9000);
    assert(!noTimeline.buffering() && noTimeline.displayedAt(9500)==500);

    Clock zeroRate;
    zeroRate.sync({2600,180000,utc},true,1,0,utc);
    zeroRate.sync({3150,180000,utc+550},false,0,550,utc+550);
    assert(zeroRate.displayedAt(7000)==3150);
    zeroRate.sync({3150,180000,utc+7000},false,1,7000,utc+7000);
    assert(zeroRate.displayedAt(7400)==3550);

    // No player, account or playback changes are required for this smoke test.
    Monitor monitor;
    for (int i=0; i<2; ++i) {
        monitor.start();
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        assert(!monitor.status().empty());
        (void)monitor.snapshot();
        monitor.stop();
        assert(!monitor.snapshot().connected);
    }
    std::cout << "SMTC clock, source filter and worker lifecycle passed\n";
}

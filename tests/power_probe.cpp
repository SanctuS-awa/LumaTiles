#include "EditorProbe.h"
#include "../src/widgets/FixedStacks.h"
#include <wtsapi32.h>

namespace {
constexpr PCWSTR systemCard=L"LumaWidgets.System.5",batteryCard=L"LumaWidgets.Battery.6";
void run(const fs::path& exe,const fs::path& dir){
    State seed;
    useFixedStacks(seed);
    seed.slot(5).visible=true;
    seed.slot(4).visible=false;
    seed.profiles.push_back(seed.capture(L"保留布局"));
    require(saveState(dir,seed),"save power fixture");
    Child app(exe,dir);
    HWND clock{};
    app.until("clock ready",[&]{
        clock=app.card(clockTitle);
        return clock&&GetPropW(clock,L"GlassFrame")&&app.dock();
    });
    const auto host=app.dock();
    const auto clockBounds=app.body(clock);
    auto frame=[&]{return INT_PTR(GetPropW(clock,L"GlassFrame"));};
    auto supply=[&](int line,int flags,int percent){
        require(app.owns(clock)&&SetPropW(clock,L"TestDevicePower",
            HANDLE(INT_PTR((1<<24)|(line<<16)|(flags<<8)|percent))),"set isolated battery sample");
        app.send(host,WM_POWERBROADCAST,PBT_APMPOWERSTATUSCHANGE);
    };
    auto page=[&](bool charging,const char* what){
        auto card=charging?batteryCard:systemCard;
        auto other=charging?systemCard:batteryCard;
        app.expect(what,[&](const State& state){
            return state.slot(charging?6:5).visible&&app.card(card)&&!app.card(other)&&
                !GetPropW(app.card(card),L"StackSliding")&&GetPropW(app.card(card),L"GlassFrame")&&
                app.card(clockTitle)==clock&&same(app.body(clock),clockBounds)&&state.profiles==seed.profiles;
        });
        return app.body(app.card(card));
    };
    supply(0,0,70);
    const auto bounds=page(false,"initial system page");
    supply(1,BATTERY_FLAG_CHARGING,70);
    require(same(bounds,page(true,"charging shows battery in place")),"moved the device stack");
    Sleep(8250);
    require(app.card(batteryCard)&&!app.card(systemCard),"charging timed out after 8 seconds");
    supply(1,BATTERY_FLAG_HIGH,100);
    page(false,"full battery on AC returns to system");
    supply(0,BATTERY_FLAG_LOW,15);
    page(true,"low battery still has priority");
    supply(0,0,55);
    page(false,"normal battery returns to system");

    // Only this process's child HWND receives scalar lifecycle messages.
    // No system broadcasts, display settings, input simulation or real sleep.
    app.send(host,WM_POWERBROADCAST,PBT_APMSUSPEND);
    app.until("suspend hides widgets",[&]{return !IsWindowVisible(clock)&&!app.card(systemCard);});
    const auto before=frame();
    app.send(host,WM_WTSSESSION_CHANGE,WTS_SESSION_LOCK);
    app.send(host,WM_DISPLAYCHANGE);
    supply(1,BATTERY_FLAG_CHARGING,55);
    app.send(host,WM_POWERBROADCAST,PBT_APMRESUMEAUTOMATIC);
    Sleep(1150);
    require(!IsWindowVisible(clock)&&frame()==before,"locked background wake drew frames");
    app.send(host,WM_WTSSESSION_CHANGE,WTS_SESSION_UNLOCK);
    app.send(host,WM_POWERBROADCAST,PBT_APMRESUMESUSPEND);
    for(int i=0;i<6;i++)app.send(host,WM_DISPLAYCHANGE);
    app.send(host,WM_SETTINGCHANGE,SPI_SETWORKAREA);
    app.until("clock redraw after resume",[&]{return frame()>before;});
    require(same(bounds,page(true,"resume rereads battery and restores stack")),"bounds changed on resume");
    Sleep(1900);
    require(!app.settings()&&same(bounds,app.body(app.card(batteryCard)))&&
            same(clockBounds,app.body(clock)),"unexpected late reflow");
    auto w=app.card(batteryCard);
    auto point=center(bounds);
    app.send(w,WM_MOUSEWHEEL,MAKEWPARAM(0,-WHEEL_DELTA),MAKELPARAM(point.x,point.y));
    page(false,"manual page override");
    supply(1,BATTERY_FLAG_CHARGING,57);
    Sleep(750);
    require(app.card(systemCard)&&!app.card(batteryCard),"manual hold lost");
    app.close();
    State result;
    require(loadState(dir,result)&&result.capture(L"")==seed.capture(L"")&&
            result.profiles==seed.profiles,"temporary updates modified unrelated state");
    note("PASS power transitions, locked wake, display burst, manual hold and saved layouts");
}
}

int wmain(int argc,wchar_t** argv){
    try{
        require(argc==3,"usage: power_probe.exe <LumaTiles.exe> <new directory>");
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        const auto exe=fs::absolute(argv[1]).lexically_normal();
        const auto dir=fs::absolute(argv[2]).lexically_normal();
        require(fs::is_regular_file(exe)&&!_wcsicmp(exe.filename().c_str(),L"LumaTiles.exe"),"missing LumaTiles.exe");
        require(fs::create_directories(dir),"refusing existing test directory");
        logFile.open(dir/L"power-probe.log");
        require(logFile.good(),"open power probe log");
        run(exe,dir);
        return 0;
    }catch(const std::exception& e){
        note(std::string("FAIL ")+e.what());
        return 1;
    }
}

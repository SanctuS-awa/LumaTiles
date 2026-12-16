#include "EditorProbe.h"

namespace {
constexpr PCWSTR countdownTitle=L"LumaWidgets.Clock.9", digitalTitle=L"LumaWidgets.Clock.7";
constexpr int showSettings=100, timeDetail=1400, enableTimer=1432, detailBack=1410, toggleDesktop=204;

int secondsLeft(HWND card){return int(INT_PTR(GetPropW(card,L"CountdownSeconds")))-1;}
TimerPhase phase(HWND card){return TimerPhase(INT_PTR(GetPropW(card,L"CountdownPhase")));}
void waitFor(const Child& app,HWND timer,TimerPhase expected,int seconds,const char* message){
    app.until(message,[&]{
        return app.owns(timer)&&IsWindowVisible(timer)&&phase(timer)==expected&&
               (seconds<0||secondsLeft(timer)==seconds);
    });
    note(std::string("PASS ")+message);
}
HWND timerPage(const Child& app,const char* message){
    HWND card{};
    app.expect(message,[&](const State& state){
        card=app.card(countdownTitle);
        return card&&state.countdownAt(9)&&state.stacked(0)&&state.slot(9).visible&&
               !app.card(clockTitle)&&!app.card(digitalTitle)&&GetPropW(card,L"GlassFrame")&&
               INT_PTR(GetPropW(card,L"StackCount"))==3&&!GetPropW(card,L"StackSliding");
    });
    return card;
}
void wheelPage(const Child& app,HWND card,int delta){
    const POINT p=center(app.body(card));
    app.send(card,WM_MOUSEWHEEL,MAKEWPARAM(0,delta),MAKELPARAM(p.x,p.y));
}
void captureTimer(const Child& app,HWND card,const fs::path& path){
    app.send(card,WM_MOUSELEAVE);
    Sleep(500);
    window_probe::capture(app,card,path);
    note("PASS captured "+path.filename().string());
}

void run(const fs::path& exe,const fs::path& dir,bool capture){
    Child app(exe,dir);
    app.expect("countdown is opt-in on a fresh desktop",[&](const State& state){
        return app.card(clockTitle)&&!state.countdownAt(9)&&!app.card(countdownTitle)&&
               GetPropW(app.card(clockTitle),L"GlassFrame");
    });
    const auto bounds=app.body(app.card(clockTitle));
    app.send(app.dock(),WM_COMMAND,showSettings);
    HWND button{};
    app.until("time detail in general settings",[&]{
        if(!app.settings())return false;
        button=GetDlgItem(app.settings(),timeDetail);
        return app.owns(button)&&IsWindowVisible(button)&&IsWindowEnabled(button);
    });
    app.send(button,BM_CLICK);
    app.send(GetDlgItem(app.settings(),enableTimer),BM_CLICK);
    app.send(GetDlgItem(app.settings(),detailBack),BM_CLICK);
    auto timer=timerPage(app,"countdown joins the clock group in place");
    require(same(bounds,app.body(timer)),"countdown moved the clock");
    const auto undo=GetDlgItem(app.settings(),1416);
    app.until("undo adding timer available",[&]{return app.owns(undo)&&IsWindowEnabled(undo);});
    app.send(undo,BM_CLICK);
    app.expect("undo restores both original faces and position",[&](const State& state){
        return app.card(clockTitle)&&!state.countdownAt(9)&&!app.card(countdownTitle)&&
               same(bounds,app.body(app.card(clockTitle)));
    });
    app.send(button,BM_CLICK);
    app.send(GetDlgItem(app.settings(),enableTimer),BM_CLICK);
    app.send(GetDlgItem(app.settings(),detailBack),BM_CLICK);
    timer=timerPage(app,"timer can be re-added after undo");
    if(app.settings())app.send(app.settings(),WM_CLOSE);
    waitFor(app,timer,TimerPhase::Ready,300,"5 minute default");
    if(capture)captureTimer(app,timer,dir/L"countdown.png");
    app.tap(timer,109,113);
    waitFor(app,timer,TimerPhase::Running,-1,"start default countdown");
    app.tap(timer,84,66);
    app.tap(timer,59,113);
    waitFor(app,timer,TimerPhase::Ready,300,"digits inert while running and cancel restores duration");
    const auto draft=[&](int value){
        const auto expected="duration picker "+std::to_string(value);
        app.until(expected.c_str(),[&]{return INT_PTR(GetPropW(timer,L"TimerDraft"))==value+1;});
        note("PASS "+expected);
    };
    const auto spin=[&](int x,int ticks){
        const auto r=app.body(timer);
        const POINT p{r.left+MulDiv(x,r.right-r.left,side),center(r).y};
        // The preceding tap queues input. Preserve its order relative to scrolling.
        require(PostMessageW(timer,WM_MOUSEWHEEL,MAKEWPARAM(0,ticks*WHEEL_DELTA),MAKELPARAM(p.x,p.y)),
                "queue duration scroll");
    };
    app.tap(timer,84,66);draft(300);
    if(capture)captureTimer(app,timer,dir/L"countdown-picker.png");
    app.tap(timer,36,39);draft(3900);
    app.tap(timer,49,135);draft(-1);
    waitFor(app,timer,TimerPhase::Ready,300,"cancel picker keeps interval");
    app.tap(timer,59,113);draft(300);
    spin(84,-5);draft(0);
    app.tap(timer,119,135);
    spin(132,15);draft(15);
    app.tap(timer,119,135);
    waitFor(app,timer,TimerPhase::Ready,15,"set 15 seconds using wheel without switching clock pages");
    app.tap(timer,109,113);
    waitFor(app,timer,TimerPhase::Running,-1,"start countdown");
    app.until("seconds tick",[&]{return secondsLeft(timer)<15;});
    app.tap(timer,109,113);
    waitFor(app,timer,TimerPhase::Paused,-1,"pause countdown");
    const int held=secondsLeft(timer);
    require(held>0&&held<15,"invalid remaining duration on pause");
    Sleep(1100);
    require(secondsLeft(timer)==held,"paused countdown kept ticking");
    app.close();

    Child resumed(exe,dir);
    timer=timerPage(resumed,"clock page retained on restart");
    waitFor(resumed,timer,TimerPhase::Paused,held,"paused duration survived restart");
    resumed.tap(timer,109,113);
    waitFor(resumed,timer,TimerPhase::Running,-1,"resume countdown");
    resumed.until("resumed clock ticks",[&]{return secondsLeft(timer)<held;});
    const int beforeSleep=secondsLeft(timer);
    resumed.send(resumed.dock(),WM_POWERBROADCAST,PBT_APMSUSPEND);
    require(!IsWindowVisible(timer),"timer visible while suspended");
    Sleep(1250);
    require(secondsLeft(timer)==beforeSleep,"timer kept painting during suspend");
    resumed.send(resumed.dock(),WM_POWERBROADCAST,PBT_APMRESUMEAUTOMATIC);
    resumed.until("elapsed time accounted for on wake",[&]{
        return IsWindowVisible(timer)&&secondsLeft(timer)<beforeSleep&&phase(timer)==TimerPhase::Running;
    });
    note("PASS countdown catches up after simulated sleep");
    if(capture){Sleep(2200);captureTimer(resumed,timer,dir/L"countdown-running.png");}
    int before=secondsLeft(timer);
    wheelPage(resumed,timer,-WHEEL_DELTA);
    resumed.until("wheel to analogue clock",[&]{return resumed.card(clockTitle)&&!resumed.card(countdownTitle);});
    Sleep(1100);
    wheelPage(resumed,resumed.card(clockTitle),WHEEL_DELTA);
    timer=timerPage(resumed,"return to countdown after page change");
    require(phase(timer)==TimerPhase::Running&&secondsLeft(timer)<before,"page change paused countdown");
    before=secondsLeft(timer);
    resumed.close();
    Sleep(1100);

    Child running(exe,dir);
    timer=timerPage(running,"running countdown retained on restart");
    require(phase(timer)==TimerPhase::Running&&secondsLeft(timer)>0&&secondsLeft(timer)<before,
            "time spent outside the app not counted");
    const auto root=running.find(L"LumaWidgets.Card",clockTitle,false);
    require(running.owns(root),"missing timer host");
    running.send(running.dock(),WM_COMMAND,toggleDesktop);
    running.expect("hide the desktop while counting down",[&](const State& state){
        return state.desktopHidden&&!running.card(countdownTitle);
    });
    running.until("countdown expires in the background",[&]{return GetPropW(root,L"CountdownFinished")!=nullptr;});
    running.send(running.dock(),WM_COMMAND,toggleDesktop);
    timer=timerPage(running,"restore timer page after background completion");
    waitFor(running,timer,TimerPhase::Done,0,"timer finished");
    if(capture)captureTimer(running,timer,dir/L"countdown-ended.png");
    running.close();

    Child finished(exe,dir);
    timer=timerPage(finished,"finished timer retained on restart");
    waitFor(finished,timer,TimerPhase::Done,0,"completed countdown does not restart");
    require(!GetPropW(finished.find(L"LumaWidgets.Card",clockTitle,false),L"CountdownFinished"),
            "repeated completion after restart");
    finished.tap(timer,59,113);
    waitFor(finished,timer,TimerPhase::Ready,15,"reset returns to original interval");
    finished.close();
}
}

int wmain(int argc,wchar_t** argv){
    try{
        const bool capture=argc==4&&!wcscmp(argv[3],L"--capture");
        require(argc==3||capture,"usage: countdown_probe.exe path/to/LumaTiles.exe new-directory [--capture]");
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
        const auto exe=fs::absolute(argv[1]).lexically_normal();
        auto dir=fs::absolute(argv[2]).lexically_normal();
        if(dir.filename().empty())dir=dir.parent_path();
        require(fs::is_regular_file(exe)&&!_wcsicmp(exe.filename().c_str(),L"LumaTiles.exe"),"missing LumaTiles.exe");
        require(fs::create_directories(dir),"refusing existing test directory");
        logFile.open(dir/L"countdown-probe.log");
        require(logFile.good(),"open countdown probe log");
        run(exe,dir,capture);
        note("PASS countdown integration");
        return 0;
    }catch(const winrt::hresult_error& e){
        note("FAIL WGC "+winrt::to_string(e.message()));
    }catch(const std::exception& e){
        note(std::string("FAIL ")+e.what());
    }
    return 1;
}

#include "EditorProbe.h"

namespace {
constexpr int pagePrev=5122,pageNext=5123,chooseCity=5128;
constexpr auto digital=L"LumaWidgets.Clock.7",weather2=L"LumaWidgets.Weather.8";
constexpr auto systemCard=L"LumaWidgets.System.5",batteryCard=L"LumaWidgets.Battery.6";
constexpr auto calendar=L"LumaWidgets.Calendar",tasks=L"LumaWidgets.Tasks";

LPARAM clientPoint(HWND w,POINT screen){
    require(ScreenToClient(w,&screen)!=FALSE,"convert card coordinates");
    return MAKELPARAM(screen.x,screen.y);
}
void hover(const Child& app,HWND w){
    app.send(w,WM_MOUSEMOVE,0,clientPoint(w,center(app.body(w))));
}
void wheel(const Child& app,HWND w,int delta,bool shift=false){
    auto p=center(app.body(w));
    app.send(w,WM_MOUSEWHEEL,MAKEWPARAM(shift?MK_SHIFT:0,delta),MAKELPARAM(p.x,p.y));
}
void capturePage(const Child& app,HWND w,const fs::path& path){
    app.until("page presented",[&]{return GetPropW(w,L"GlassFrame")&&GetPropW(w,L"HasWallpaper");});
    Sleep(450);
    hover(app,w);
    Sleep(180);
    window_probe::capture(app,w,path);
    note("PASS captured "+path.filename().string());
}

bool fixed(const State& s){
    if(s.stacks.size()!=4||s.stacks[0].members!=std::vector<int>{0,7}||
       s.stacks[1].members!=std::vector<int>{1,2}||s.stacks[2].members!=std::vector<int>{3,8}||
       s.stacks[3].members!=std::vector<int>{5,6}||s.extras.size()!=4)return false;
    for(const auto& g:s.stacks){
        int shown=0;
        auto anchor=s.slot(g.members.front());anchor.visible=false;
        for(int i:g.members){
            auto slot=s.slot(i);shown+=slot.visible;slot.visible=false;
            if(slot!=anchor||s.wideAt(i)!=s.wideAt(g.members.front()))return false;
        }
        if(shown>1)return false;
    }
    return !s.stacks[0].automatic&&s.stacks[1].automatic&&!s.stacks[2].automatic&&s.stacks[3].automatic;
}
void fixedGroups(const fs::path& exe,const fs::path& dir,bool shots){
    Child app(exe,dir);
    app.expect("fresh install creates fixed stacks", [&](const State& s){
        return fixed(s)&&app.card(clockTitle)&&app.card(calendar)&&app.card(weatherTitle)&&
            !app.card(digital)&&!app.card(tasks)&&!app.card(weather2)&&!app.card(systemCard);
    });
    app.open();
    auto panel=app.panel();
    for(int id:{5010,5020,5030,5110,5120,5121,5124,5125,5126,5127})
        require(!GetDlgItem(panel,id),"unexpected composition control");
    require(!GetDlgItem(app.settings(),1306),"duplicate stacks editor");
    for(int i=0;i<5;++i)app.control(groupSwitch+i);
    app.control(chooseCity);
    app.click(groupSwitch+3);
    app.expect("enable device pair, one visible face",[&](const State& s){
        return fixed(s)&&s.slot(5).visible!=s.slot(6).visible&&(app.card(systemCard)||app.card(batteryCard));
    });
    if(shots)app.capture(L"stack-settings.png");
    app.click(pageNext);
    app.expect("switch fixed weather page from settings",[&](const State& s){
        return fixed(s)&&s.slot(8).visible&&app.card(weather2)&&!app.card(weatherTitle);
    });
    app.click(pagePrev);
    app.until("front weather restored",[&]{return app.card(weatherTitle)&&!app.card(weather2);});
    app.click(groupSwitch+1);
    app.expect("one switch hides both agenda pages",[&](const State& s){
        return fixed(s)&&!s.slot(1).visible&&!s.slot(2).visible;
    });
    app.click(groupSwitch+1);
    app.finishEditing();
    auto clock=app.card(clockTitle);
    const auto anchor=app.body(clock);
    app.tap(clock,84,84);
    app.expect("click switches clocks in place",[&](const State& s){
        return fixed(s)&&s.slot(7).visible&&!app.card(clockTitle)&&app.card(digital)&&same(app.body(app.card(digital)),anchor);
    });
    wheel(app,app.card(digital),WHEEL_DELTA);
    app.until("reverse clock wheel",[&]{return app.card(clockTitle)&&!app.card(digital);});
    auto system=app.card(systemCard);
    if(!system){
        wheel(app,app.card(batteryCard),-WHEEL_DELTA);
        app.until("system page",[&]{return app.card(systemCard)&&!app.card(batteryCard);});
        system=app.card(systemCard);
    }
    if(shots){
        app.until("actual CPU sample",[&]{return GetPropW(system,L"SystemCpu")!=nullptr;});
        capturePage(app,system,dir/L"stack-system.png");
    }
    auto bounds=app.body(system);
    wheel(app,system,-WHEEL_DELTA/2);
    require(!app.card(batteryCard),"switched on partial wheel");
    wheel(app,system,-WHEEL_DELTA/2);
    app.expect("two half detents turn one page at fixed position",[&](const State& s){
        return fixed(s)&&s.slot(6).visible&&app.card(batteryCard)&&!app.card(systemCard)&&
               same(app.body(app.card(batteryCard)),bounds);
    });
    if(shots)capturePage(app,app.card(batteryCard),dir/L"stack-battery.png");
    app.send(app.card(batteryCard),WM_COMMAND,241);
    app.expect("minus hides whole group and keeps both pages",[&](const State& s){
        return fixed(s)&&!s.slot(5).visible&&!s.slot(6).visible;
    });
    app.close();

    State seed;
    seed.tasks={{L"给绿植浇水",false},{L"整理相册",false},{L"取快递",true}};
    SYSTEMTIME today{};GetLocalTime(&today);
    seed.dates={{today.wYear,today.wMonth,today.wDay,L"纪念日"}};
    seed.locked=true;seed.zoom=90;
    seed.doubleWidth[1]=seed.doubleWidth[2]=false;
    seed.city=L"南昌";
    Extra second;second.kind=Kind::Weather;second.city=L"杭州";second.wideCard=true;
    seed.extras.push_back(second);
    seed.slot(1).visible=false;
    seed.stacks={{{2,1},0,false}};
    seed.profiles.push_back(seed.capture(L"通勤"));
    require(saveState(dir,seed),"seed old custom stack");
    Child legacy(exe,dir);
    legacy.expect("migrate active and saved layouts, prioritize special date",[&](const State& s){
        return fixed(s)&&s.profiles.size()==1&&s.profiles.front().stacks.size()==4&&
            s.dates==seed.dates&&s.tasks.size()==3&&s.city==seed.city&&s.cityAt(8)==second.city&&
            s.locked&&s.slot(1).visible&&legacy.card(calendar)&&!legacy.card(tasks);
    });
    auto month=legacy.card(calendar);
    if(shots)capturePage(legacy,month,dir/L"stack-calendar.png");
    wheel(legacy,month,-WHEEL_DELTA,true);
    legacy.until("shift wheel inside calendar",[&]{return INT_PTR(GetPropW(month,L"MonthOffset"))==1;});
    wheel(legacy,month,WHEEL_DELTA,true);
    require(!GetPropW(month,L"MonthOffset"),"calendar offset");
    wheel(legacy,month,-WHEEL_DELTA);
    auto manual=legacy.expect("wheel shows reminders while locked",[&](const State& s){
        return fixed(s)&&s.slot(2).visible&&legacy.card(tasks)&&!legacy.card(calendar);
    });
    if(shots)capturePage(legacy,legacy.card(tasks),dir/L"stack-tasks.png");
    Sleep(400);
    require(legacy.card(tasks)&&!legacy.card(calendar),"manual choice overridden");
    legacy.send(legacy.card(tasks),WM_COMMAND,242);
    legacy.expect("resize entire agenda",[](const State& s){return fixed(s)&&s.wideAt(1)&&s.wideAt(2);});
    legacy.send(legacy.dock(),WM_COMMAND,204);
    legacy.expect("hide all",[](const State& s){return fixed(s)&&!s.anyVisible();});
    legacy.send(legacy.dock(),WM_COMMAND,204);
    legacy.expect("show all reveals only front pages",[](const State& s){
        return fixed(s)&&s.slot(0).visible&&s.slot(2).visible&&!s.slot(1).visible&&s.slot(3).visible;
    });
    legacy.close();
    manual.dates.clear();
    manual.slot(1).visible=true;manual.slot(2).visible=false;
    manual.stacks[1].active=0;
    require(saveState(dir,manual),"ordinary date setup");
    Child ordinary(exe,dir);
    ordinary.until("reminders replace calendar after restart",[&]{
        return ordinary.card(tasks)&&!ordinary.card(calendar);
    });
    ordinary.expect("unfinished reminders prioritized after restart",[](const State& s){
        return fixed(s)&&s.slot(2).visible;
    });
    ordinary.close();
}
}

int wmain(int argc,wchar_t** argv){
    try{
        const bool shots=argc==4&&!wcscmp(argv[3],L"--capture");
        require(argc==3||shots,"usage: stack_probe.exe path/to/LumaTiles.exe new-directory [--capture]");
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
        const auto exe=fs::absolute(argv[1]).lexically_normal();
        auto dir=fs::absolute(argv[2]).lexically_normal();
        if(dir.filename().empty())dir=dir.parent_path();
        require(fs::is_regular_file(exe)&&!_wcsicmp(exe.filename().c_str(),L"LumaTiles.exe"),"missing LumaTiles.exe");
        require(fs::create_directories(dir),"refusing existing test directory");
        logFile.open(dir/L"stack-probe.log");
        require(logFile.good(),"open stack probe log");
        fixedGroups(exe,dir,shots);
        note("PASS smart stack integration");
        return 0;
    }catch(const winrt::hresult_error& e){
        note("FAIL WGC "+winrt::to_string(e.message()));
    }catch(const std::exception& e){
        note(std::string("FAIL ")+e.what());
    }
    return 1;
}

#include "EditorProbe.h"

namespace {
constexpr int pagePrev=5122,pageNext=5123,chooseCity=5128;
constexpr auto digital=L"LumaWidgets.Clock.7",weather2=L"LumaWidgets.Weather.8";
constexpr auto systemCard=L"LumaWidgets.System.5",batteryCard=L"LumaWidgets.Battery.6";
constexpr auto calendar=L"LumaWidgets.Calendar",tasks=L"LumaWidgets.Tasks";
constexpr PCWSTR titles[]={clockTitle,calendar,tasks,weatherTitle,L"LumaWidgets.Music",systemCard,
                           batteryCard,digital,weather2};
constexpr int primary[]={0,1,3,5};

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
    for(int row=0;row<int(std::size(primary));++row){
        const auto& g=s.stacks[row];
        if(g.active<0||g.active>=int(g.members.size()))return false;
        auto anchor=s.slot(g.members.front());anchor.visible=false;
        for(int i:g.members){
            auto slot=s.slot(i);
            if(slot.visible&&(i!=g.members[g.active]||!g.included(g.active)))return false;
            slot.visible=false;
            if(s.groupOf(i)!=row||s.stacked(i)!=(g.enabled&&g.pageCount()>1)||
               s.wideAt(i)!=s.wideAt(g.members.front()))return false;
            if(slot!=anchor)return false;
        }
    }
    return !s.stacks[0].automatic&&s.stacks[1].automatic&&!s.stacks[2].automatic&&s.stacks[3].automatic;
}

bool windowsMatch(const Child& app,const State& s){
    if(!fixed(s)||!s.slot(4).visible||s.groupOf(4)>=0)return false;
    std::vector<RECT> visible;
    for(int i=0;i<int(std::size(titles));++i){
        auto card=app.card(titles[i]);
        if(bool(card)!=s.slot(i).visible)return false;
        if(!card)continue;
        if(!GetPropW(card,L"GlassFrame")||INT_PTR(GetPropW(card,L"StackCount"))!=(s.stacked(i)?2:0))
            return false;
        auto bounds=app.body(card);
        for(auto other:visible)if(overlaps(bounds,other))return false;
        visible.push_back(bounds);
    }
    return true;
}
void toggle(const Child& app,int row,bool enabled,bool shown,const char* label){
    const auto control=app.control(stackSwitch+row);
    require(app.send(control,BM_GETCHECK)==(enabled?BST_UNCHECKED:BST_CHECKED),"wrong initial switch");
    const auto before=app.expect("stable front before toggle",[&](const State& s){return windowsMatch(app,s);});
    const auto& group=before.stacks[row];
    const int front=group.members[group.active];
    const auto bounds=shown?app.body(app.card(titles[front])):RECT{};
    app.send(control,BM_CLICK);
    app.expect(label,[&](const State& s){
        if(!windowsMatch(app,s)||s.stacks[row].enabled!=enabled)return false;
        const auto& after=s.stacks[row];
        const int live=after.members[after.active];
        if((!enabled||!group.automatic)&&front!=live)return false;
        if(s.slot(live).visible!=shown||(shown&&!same(bounds,app.body(app.card(titles[live])))))return false;
        return app.send(control,BM_GETCHECK)==(enabled?BST_CHECKED:BST_UNCHECKED);
    });
}

void selectPinned(const Child& app,int row,int page,const char* label){
    app.click(pinnedPage+row);
    app.expect(label,[&](const State& s){
        return windowsMatch(app,s)&&!s.stacks[row].enabled&&s.stacks[row].active==page&&
               s.slot(s.stacks[row].members[page]).visible;
    });
}

void rememberWeather(const Child& app,const fs::path& exe,const fs::path& dir){
    app.open();
    app.click(pageNext);
    app.expect("select second city before pinning",[&](const State& s){
        return windowsMatch(app,s)&&s.stacked(3)&&s.slot(8).visible;
    });
    toggle(app,2,false,true,"pin only the second city at the existing location");
    app.control(chooseCity);
    // Give the second card a non-default location so simply re-running
    // automatic layout could not pass the round-trip check.
    const auto second=app.card(weather2);
    MONITORINFO monitor{sizeof(monitor)};
    require(GetMonitorInfoW(MonitorFromWindow(second,MONITOR_DEFAULTTONEAREST),&monitor),"read test work area");
    const auto original=app.body(second);
    const POINT dest{monitor.rcWork.left+(original.right-original.left)/2+12,
                     monitor.rcWork.top+(original.bottom-original.top)/2+12};
    auto settings=app.rect(app.settings());
    require(!PtInRect(&settings,dest),"weather test move must be outside settings");
    app.drag(second,dest);
    app.expect("move pinned weather to a non-default position",[&](const State& s){
        return windowsMatch(app,s)&&s.slot(8).visible&&s.slot(8).placed&&!same(original,app.body(second));
    });
    const auto moved=app.body(second);
    auto pinned=[&](const Child& child,const State& s,int index){
        return windowsMatch(child,s)&&!s.stacks[2].enabled&&s.slot(index).visible&&
            same(child.body(child.card(titles[index])),moved);
    };
    app.finishEditing();
    wheel(app,second,WHEEL_DELTA);
    app.expect("wheel leaves pinned weather on the second city",[&](const State& s){return pinned(app,s,8);});
    app.close();

    Child restarted(exe,dir);
    restarted.expect("second city and its position survive restart",[&](const State& s){
        return pinned(restarted,s,8)&&s.stacks[3].pageCount()==0;
    });
    restarted.open();
    restarted.click(pagePrev);
    restarted.expect("previous city replaces the pinned page in place",[&](const State& s){return pinned(restarted,s,3);});
    restarted.click(pageNext);
    restarted.expect("next city replaces the pinned page in place",[&](const State& s){return pinned(restarted,s,8);});
    restarted.tap(restarted.card(weather2),6,6);
    restarted.expect("minus on pinned weather leaves the other city in place",[&](const State& s){
        return pinned(restarted,s,3)&&!s.stacks[2].included(1);
    });
    restarted.click(pageNext);
    restarted.expect("city arrow restores the removed weather page",[&](const State& s){
        return pinned(restarted,s,8)&&s.stacks[2].pageCount()==2;
    });
    restarted.click(pinnedPage+3);
    restarted.expect("restore one device from an empty slot without restoring both",[&](const State& s){
        return windowsMatch(restarted,s)&&!s.stacks[3].enabled&&s.stacks[3].pageCount()==1&&
               s.slot(6).visible&&!s.slot(5).visible;
    });
    restarted.tap(restarted.card(batteryCard),6,6);
    restarted.expect("last page is gone before the general switch is used",[&](const State& s){
        return windowsMatch(restarted,s)&&s.stacks[3].pageCount()==0;
    });
    restarted.send(restarted.dock(),WM_COMMAND,showDevices);
    restarted.expect("general switch restores only the last removed page",[&](const State& s){
        return windowsMatch(restarted,s)&&s.stacks[3].pageCount()==1&&s.slot(6).visible;
    });
    toggle(restarted,2,true,true,"restore weather stack after restart");
    restarted.finishEditing();
    wheel(restarted,restarted.card(weather2),WHEEL_DELTA);
    restarted.expect("wheel switches cities again after re-enabling",[&](const State& s){
        return windowsMatch(restarted,s)&&s.stacked(3)&&s.slot(3).visible&&same(moved,restarted.body(restarted.card(weatherTitle)));
    });
    restarted.close();
}

void fixedGroups(const fs::path& exe,const fs::path& dir,bool shots){
    Child app(exe,dir);
    app.expect("fresh install creates fixed stacks", [&](const State& s){
        return windowsMatch(app,s)&&app.card(clockTitle)&&app.card(calendar)&&app.card(weatherTitle)&&
            !app.card(digital)&&!app.card(tasks)&&!app.card(weather2)&&!app.card(systemCard);
    });
    app.open();
    auto panel=app.panel();
    for(int id:{5010,5020,5030,5110,5120,5121,5124,5125,5126,5127})
        require(!GetDlgItem(panel,id),"unexpected composition control");
    require(!GetDlgItem(app.settings(),1306),"duplicate stacks editor");
    for(int i=0;i<int(std::size(primary));++i)
        require(app.send(app.control(stackSwitch+i),BM_GETCHECK)==BST_CHECKED,"stack not enabled by default");
    require(!GetDlgItem(panel,stackSwitch+4),"unexpected music switch in Smart Stacks");
    app.control(chooseCity);
    if(shots)app.capture(L"stack-settings.png");
    toggle(app,3,false,false,"pinning hidden devices keeps both hidden");
    toggle(app,1,false,true,"pin only the visible calendar");
    selectPinned(app,1,1,"replace the pinned calendar with reminders");
    toggle(app,0,false,true,"keep only the analog clock");
    selectPinned(app,0,1,"replace the pinned analog clock with the digital clock");
    if(shots)app.capture(L"stack-pinned.png");
    selectPinned(app,1,0,"return to the pinned calendar");
    toggle(app,1,true,true,"restore automatic agenda stack");
    selectPinned(app,0,0,"return to the pinned analog clock");
    toggle(app,0,true,true,"restore clock stack");
    app.send(app.dock(),WM_COMMAND,showDevices);
    app.expect("show only the selected device with stacking still off",[&](const State& s){
        return windowsMatch(app,s)&&!s.stacked(5)&&s.slot(5).visible;
    });
    toggle(app,3,true,true,"enable smart device switching");
    toggle(app,3,false,true,"pin only the current device");
    const bool wasBattery=app.card(batteryCard)!=nullptr;
    selectPinned(app,3,wasBattery?0:1,"switch the pinned device");
    toggle(app,3,true,true,"restore automatic device stack");
    app.click(pageNext);
    app.expect("switch fixed weather page from settings",[&](const State& s){
        return fixed(s)&&s.slot(8).visible&&app.card(weather2)&&!app.card(weatherTitle);
    });
    app.click(pagePrev);
    app.until("front weather restored",[&]{return app.card(weatherTitle)&&!app.card(weather2);});
    app.finishEditing();
    auto clock=app.card(clockTitle);
    const auto anchor=app.body(clock);
    app.tap(clock,84,84);
    app.expect("click switches clocks in place",[&](const State& s){
        return fixed(s)&&s.slot(7).visible&&!app.card(clockTitle)&&app.card(digital)&&same(app.body(app.card(digital)),anchor);
    });
    app.open();
    toggle(app,0,false,true,"disabling a stack with the second clock on top keeps it there");
    app.finishEditing();
    wheel(app,app.card(digital),WHEEL_DELTA);
    app.expect("wheel cannot replace the pinned digital clock",[&](const State& s){
        return windowsMatch(app,s)&&!s.stacked(0)&&s.slot(7).visible&&same(app.body(app.card(digital)),anchor);
    });
    app.open();
    toggle(app,0,true,true,"re-enable clock switching on the digital page");
    app.finishEditing();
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
    app.open();
    auto battery=app.card(batteryCard);
    app.until("edit controls ready",[&]{return GetPropW(battery,L"WidgetEditing")&&!GetPropW(battery,L"StackSliding");});
    const int inset=MulDiv(6,bounds.bottom-bounds.top,side);
    const auto minus=clientPoint(battery,{bounds.left+inset,bounds.top+inset});
    const auto away=clientPoint(battery,center(bounds));
    app.send(battery,WM_LBUTTONDOWN,MK_LBUTTON,minus);
    if(INT_PTR(GetPropW(battery,L"GlassMotion"))==2)
        app.until("press contracts toward minus",[&]{return INT_PTR(GetPropW(battery,L"GlassReveal"))>=55;});
    app.send(battery,WM_MOUSEMOVE,MK_LBUTTON,away);
    app.send(battery,WM_LBUTTONUP,0,away);
    app.until("cancelled minus settles",[&]{return !GetPropW(battery,L"GlassReveal")&&!GetPropW(battery,L"GlassMoving");});
    app.expect("cancel minus without moving or removing card",[&](const State& s){
        return app.card(batteryCard)==battery&&s.stacks[3].included(1)&&same(bounds,app.body(battery));
    });
    app.tap(app.card(batteryCard),6,6);
    app.expect("minus removes only battery and shows system in place",[&](const State& s){
        return windowsMatch(app,s)&&s.stacks[3].enabled&&!s.stacks[3].included(1)&&s.slot(5).visible&&
               same(app.body(app.card(systemCard)),bounds);
    });
    require(app.send(app.control(stackSwitch+3),BM_GETCHECK)==BST_CHECKED,"minus changed the smart stack preference");
    if(shots)app.capture(L"stack-restore.png");
    app.finishEditing();
    wheel(app,app.card(systemCard),-WHEEL_DELTA);
    app.expect("wheel skips a removed page",[&](const State& s){
        return windowsMatch(app,s)&&s.slot(5).visible&&!s.stacks[3].included(1);
    });
    app.open();
    app.click(pinnedPage+3);
    app.expect("settings restores the removed battery to the stack",[&](const State& s){
        return windowsMatch(app,s)&&s.stacked(5)&&s.stacks[3].pageCount()==2&&s.slot(6).visible;
    });
    toggle(app,3,false,true,"pin the restored battery");
    app.send(app.card(batteryCard),WM_COMMAND,241);
    app.expect("hide this widget removes only the pinned battery",[&](const State& s){
        return windowsMatch(app,s)&&!s.stacks[3].enabled&&!s.stacks[3].included(1)&&s.slot(5).visible;
    });
    app.tap(app.card(systemCard),6,6);
    app.expect("removing the last device leaves the slot empty",[&](const State& s){
        return windowsMatch(app,s)&&!s.stacks[3].enabled&&s.stacks[3].pageCount()==0&&
               !s.slot(5).visible&&!s.slot(6).visible;
    });
    app.finishEditing();
    rememberWeather(app,exe,dir);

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
    legacy.expect("hide all",[](const State& s){return fixed(s)&&s.desktopHidden&&s.anyVisible();});
    legacy.send(legacy.dock(),WM_COMMAND,204);
    legacy.expect("show all reveals only front pages",[](const State& s){
        return fixed(s)&&!s.desktopHidden&&s.slot(0).visible&&s.slot(2).visible&&!s.slot(1).visible&&s.slot(3).visible;
    });
    legacy.open();
    toggle(legacy,1,false,true,"pin reminders despite today's calendar event");
    legacy.close();
    Child pinnedAgenda(exe,dir);
    pinnedAgenda.expect("pinned reminders survive startup",[&](const State& s){
        return windowsMatch(pinnedAgenda,s)&&!s.stacked(1)&&s.slot(2).visible;
    });
    // Restart clears the manual hold. Give the automatic priority timer
    // time to run with today's calendar event still present.
    Sleep(400);
    pinnedAgenda.expect("a special date cannot override pinned reminders",[&](const State& s){
        return windowsMatch(pinnedAgenda,s)&&!s.stacked(1)&&s.slot(2).visible;
    });
    pinnedAgenda.open();
    selectPinned(pinnedAgenda,1,0,"choose the calendar on a special date");
    auto location=pinnedAgenda.body(pinnedAgenda.card(calendar));
    pinnedAgenda.tap(pinnedAgenda.card(calendar),6,6);
    pinnedAgenda.expect("minus removes the calendar, leaving reminders at the same location",[&](const State& s){
        return windowsMatch(pinnedAgenda,s)&&!s.stacks[1].included(0)&&s.slot(2).visible&&
               same(location,pinnedAgenda.body(pinnedAgenda.card(tasks)));
    });
    if(shots)pinnedAgenda.capture(L"stack-reminders-only.png");
    toggle(pinnedAgenda,1,true,true,"re-enable stacking with just reminders");
    pinnedAgenda.close();
    Child remaining(exe,dir);
    remaining.expect("an event cannot restore a removed calendar on restart",[&](const State& s){
        return windowsMatch(remaining,s)&&s.stacks[1].enabled&&!s.stacks[1].included(0)&&
               s.slot(2).visible&&s.tasks.size()==3&&s.dates==seed.dates;
    });
    Sleep(450);
    require(remaining.card(tasks)&&!remaining.card(calendar),"removed calendar returned on automatic timer");
    remaining.open();
    remaining.click(pinnedPage+1);
    remaining.expect("restore the selected calendar with events and reminders intact",[&](const State& s){
        return windowsMatch(remaining,s)&&s.stacked(1)&&s.slot(1).visible&&
               s.tasks.size()==3&&s.dates==seed.dates;
    });
    remaining.close();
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

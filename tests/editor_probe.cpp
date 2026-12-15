#include "EditorProbe.h"

namespace {

// Inspect the actual swap chains without mouse interaction or activating
// Settings. Use only the private forecast fixture and Windows system data.
void captureDevices(const fs::path& exe,const fs::path& dir){
    State scene;
    for(auto& slot:scene.slots)slot.visible=false;
    auto addCard=[&](Kind kind,bool wideCard,double x,double y){
        Extra card;
        card.kind=kind;card.wideCard=wideCard;
        card.slot.placed=true;card.slot.x=x;card.slot.y=y;
        scene.extras.push_back(card);
    };
    addCard(Kind::System,true,.91,.30);
    addCard(Kind::Battery,false,.73,.56);
    addCard(Kind::Weather,true,.91,.77);
    addCard(Kind::System,false,.86,.56);
    addCard(Kind::Battery,true,.61,.30);
    require(saveState(dir,scene),"seed isolated device previews");
    Child proof(exe,dir,true);
    auto sys= L"LumaWidgets.System.5";
    auto rain=L"LumaWidgets.Weather.7";
    proof.until("real numeric samples",[&]{
        auto w=proof.card(sys);
        return w&&GetPropW(w,L"SystemRam")&&GetPropW(w,L"SystemCpu")&&proof.card(rain);
    });
    auto shot=[&](PCWSTR title,PCWSTR file){
        auto w=proof.card(title);
        require(proof.owns(w),"missing owned device window");
        require(GetPropW(w,L"HasWallpaper")!=nullptr,"card is stuck on fallback after wallpaper loaded");
        return window_probe::capture(proof,w,dir/file);
    };
    auto first=shot(rain,L"rain.png");
    Sleep(750);
    auto second=shot(rain,L"rain-next.png");
    if(INT_PTR(GetPropW(proof.card(rain),L"GlassMotion"))==2){
        require(GetPropW(proof.card(rain),L"RainAmount")&&first.pixels!=second.pixels,
            "rendered drops should move");
        note("PASS two WGC captures of rain differ");
    }
    shot(L"LumaWidgets.Battery.6",L"battery-compact.png");
    shot(L"LumaWidgets.Battery.9",L"battery-wide.png");
    shot(L"LumaWidgets.System.8",L"system-compact.png");
    // A full minute covers one complete, real 30-sample history.
    Sleep(59000);
    shot(sys,L"system-wide.png");
    note("PASS both hardware sizes captured");
}

void contactProbe(const fs::path& exe,const fs::path& dir,bool shots);
void exercise(const fs::path& exe,const fs::path& dir,bool shots){
    State seed;seed.locked=true;seed.zoom=85;
    seed.tasks={{L"测试提醒",false}};
    seed.dates={{2028,2,29,L"纪念日"}};
    seed.city=L"南昌";seed.latitude=28.68;seed.longitude=115.86;
    seed.slot(0)={true,true,L"",.98,.06};
    seed.slot(3)={true,true,L"",.98,.48};
    require(saveState(dir,seed),"seed private state");
    Child app(exe,dir);
    app.open();
    const auto intact=[&](const State& s){
        return s.locked&&s.city==seed.city&&s.latitude==seed.latitude&&s.longitude==seed.longitude&&
               s.tasks.size()==1&&s.tasks[0].text==seed.tasks[0].text&&!s.tasks[0].done&&
               s.dates==seed.dates&&!s.musicOnline&&s.stacks.size()==4;
    };
    app.expect("old content normalized without losing data",[&](const State& s){
        return intact(s)&&s.slot(2).visible&&app.card(L"LumaWidgets.Tasks");
    });
    if(shots)app.capture(L"groups.png");
    auto clock=app.card(clockTitle),weather=app.card(weatherTitle);
    const auto origin=app.body(weather),anchor=app.body(clock);
    require(!overlaps(origin,anchor),"independent hosts");
    const auto dest=center(anchor);
    auto settings=app.rect(app.settings());
    require(!PtInRect(&settings,dest),"drop point outside settings");
    Sleep(1000);
    app.drag(weather,dest,true);
    app.expect("cancel grid preview preserves both groups",[&](const State& s){
        return intact(s)&&same(origin,app.body(weather))&&same(anchor,app.body(clock));
    });
    app.drag(weather,dest);
    app.expect("dropping reflows complete groups",[&](const State& s){
        return intact(s)&&s.slot(3).placed&&s.slot(3).x==s.slot(8).x&&s.slot(3).y==s.slot(8).y&&
            !same(origin,app.body(weather))&&!overlaps(app.body(clock),app.body(weather));
    });
    app.send(app.dock(),WM_COMMAND,showDevices);
    app.expect("enable devices together",[&](const State& s){
        return intact(s)&&s.stacked(5)&&s.slot(5).visible!=s.slot(6).visible;
    });
    app.save(workLayout);
    auto saved=app.expect("save a complete desktop",[&](const State& s){
        return intact(s)&&s.profiles.size()==1&&s.profiles[0]==s.capture(workLayout);
    });
    app.click(catalog);
    app.send(app.dock(),WM_COMMAND,showDevices);
    app.send(app.dock(),WM_COMMAND,showAgenda);
    app.click(stackSwitch+3);
    app.click(stackSwitch+1);
    auto hidden=[&](const Child& child,const State& s){
        return intact(s)&&!s.stacked(5)&&!s.stacked(1)&&!s.slot(5).visible&&!s.slot(6).visible&&
               !s.slot(1).visible&&!s.slot(2).visible&&!child.card(L"LumaWidgets.System.5")&&
               !child.card(L"LumaWidgets.Battery.6")&&!child.card(L"LumaWidgets.Calendar")&&
               !child.card(L"LumaWidgets.Tasks");
    };
    app.expect("pinning two hidden groups keeps their windows hidden",[&](const State& s){return hidden(app,s);});
    app.save(focusLayout);
    auto quiet=app.expect("save second layout",[&](const State& s){
        return intact(s)&&s.profiles.size()==2&&s.capture(focusLayout)==s.profiles[1];
    });
    if(shots)app.capture(L"layouts.png");
    app.click(applyLayout);
    app.expect("apply restores positions, visibility and stacking",[&](const State& s){
        return intact(s)&&s.capture(workLayout)==saved.profiles[0];
    });
    app.close();
    Child restarted(exe,dir);
    restarted.open();
    restarted.click(layouts);
    restarted.click(applyLayout+2);
    restarted.expect("apply quiet layout after restart",[&](const State& s){
        return hidden(restarted,s)&&s.capture(focusLayout)==quiet.profiles[1]&&
               s.profiles==quiet.profiles;
    });
    restarted.click(applyLayout+1);
    restarted.expect("first delete click requests confirmation",[&](const State& s){return s.profiles==quiet.profiles;});
    restarted.click(applyLayout+1);
    restarted.expect("confirmed deletion preserves active layout",[&](const State& s){
        return intact(s)&&s.profiles.size()==1&&s.profiles[0]==quiet.profiles[1];
    });
    restarted.close();
    contactProbe(exe,dir,shots);
    note("PASS editor integration");
}

void contactProbe(const fs::path& exe,const fs::path& dir,bool shots){
    auto property=[](HWND w,PCWSTR key){return int(INT_PTR(GetPropW(w,key)));};
    State pair;
    for(auto& slot:pair.slots)slot.visible=false;
    pair.locked=false;
    Extra first,other;
    first.kind=Kind::System;other.kind=Kind::Battery;
    first.slot.placed=other.slot.placed=true;
    first.slot.x=.44;other.slot.x=.85;
    first.slot.y=other.slot.y=.36;
    pair.extras={first,other};
    require(saveState(dir,pair),"seed two independent windows");
    // Only test the gesture's own invalidations here. A moving wallpaper
    // legitimately repaints a stationary widget while its values stay put.
    dock::Config still;
    still.wallpaperMode=2;
    require(dock::save(dir.wstring(),still),"select static wallpaper for idle check");
    Child contact(exe,dir,true);
    HWND moving{},fixed{};
    contact.until("pair appears",[&]{
        moving=contact.card(L"LumaWidgets.System.5");fixed=contact.card(L"LumaWidgets.Battery.6");
        return property(moving,L"GlassMotion")&&property(fixed,L"GlassMotion");
    });
    const auto start=contact.body(moving),target=contact.body(fixed);
    auto local=[&](POINT p){
        require(ScreenToClient(moving,&p)!=FALSE,"map joint movement");
        return MAKELPARAM(p.x,p.y);
    };
    // Drag from an off-centre point and preserve this grip throughout.
    const int span=start.right-start.left;
    auto grip=center(start);
    grip.x+=span/4;
    grip.y-=span/6;
    auto atGap=[&](int dip){return POINT{
        target.left-span-MulDiv(dip,span,side)+grip.x-start.left,target.top+grip.y-start.top};};
    auto nearSide=atGap(14);
    const bool enhanced=property(moving,L"GlassMotion")==2;
    if(shots){
        contact.until("system reading before touch",[&]{return property(moving,L"SystemCpu")!=0;});
        window_probe::capture(contact,moving,dir/L"rest.png");
    }
    contact.send(moving,WM_MOUSEMOVE,0,local(grip));
    contact.send(moving,WM_LBUTTONDOWN,MK_LBUTTON,local(grip));
    if(enhanced){
        contact.until("depth response",[&]{
            return property(moving,L"ContentShift")>1250;
        });
        note("PASS off-centre content parallax");
        if(shots){
            Sleep(200);
            window_probe::capture(contact,moving,dir/L"pressure.png");
        }
    }
    auto pairShot=[&](const std::wstring& name){
        if(!shots)return;
        const auto a=contact.rect(moving),b=contact.rect(fixed);
        window_probe::capture(contact,moving,dir/(name+L"-left.png"));
        window_probe::capture(contact,fixed,dir/(name+L"-right.png"));
        std::ofstream coords(dir/(name+L"-offset.txt"));
        coords<<b.left-a.left<<" "<<b.top-a.top<<"\n";
    };
    contact.send(moving,WM_MOUSEMOVE,MK_LBUTTON,local(nearSide));
    if(enhanced){
        contact.until("elastic edges pull toward one another",[&]{
            return property(moving,L"ElasticJoin")>800&&property(fixed,L"ElasticJoin")>800;
        });
        require(property(moving,L"DragObserved")!=0,"velocity must deform the dragged widget");
        note("PASS native velocity deformation and two window edges join");
        contact.until("settled contact",[&]{return !property(moving,L"GlassMoving")&&!property(fixed,L"GlassMoving");});
        pairShot(L"joined");
        for(int gapDips:{22,30,36}){
            const auto before=property(moving,L"GlassFrame");
            nearSide=atGap(gapDips);
            contact.send(moving,WM_MOUSEMOVE,MK_LBUTTON,local(nearSide));
            contact.until("join stretches",[&]{return property(moving,L"GlassFrame")>before;});
            Sleep(45);
        }
        contact.until("stretched neck stable",[&]{return !property(moving,L"GlassMoving");});
        require(property(moving,L"ElasticJoin")>940&&property(fixed,L"ElasticJoin")>940,
                "shared surface ended before the release distance");
        pairShot(L"stretched");
        nearSide=atGap(50);
        contact.send(moving,WM_MOUSEMOVE,MK_LBUTTON,local(nearSide));
        contact.until("break contact while pointer held",[&]{
            return !property(moving,L"GlassMoving")&&!property(fixed,L"GlassMoving")&&
                   !property(moving,L"ElasticJoin")&&!property(fixed,L"ElasticJoin");
        });
        pairShot(L"separated");
        note("PASS stretched contact remains at 36 DIP and releases by 50 DIP");
    }
    contact.send(moving,WM_LBUTTONUP,0,local(nearSide));
    contact.send(moving,WM_MOUSELEAVE);
    contact.until("both contact edges release",[&]{
        return !property(moving,L"GlassMoving")&&!property(fixed,L"GlassMoving")&&
               !property(moving,L"ElasticJoin")&&!property(fixed,L"ElasticJoin")&&
               !property(moving,L"ElasticDrag")&&!property(moving,L"ContentShift");
    });
    contact.expect("release separates both edges and saves the drop",[&](const State& s){
        return s.extras.size()==2&&s.extras[0].slot.x>.2&&s.extras[1].slot==other.slot;
    });
    const int idle=property(fixed,L"GlassFrame");
    Sleep(450);
    require(idle==property(fixed,L"GlassFrame"),"settled battery should not keep painting");
    note("PASS settled battery stays idle");
}
}

int wmain(int argc,wchar_t** argv){
    try{
        const bool shots=argc==4&&!wcscmp(argv[3],L"--capture");
        const bool devices=argc==4&&!wcscmp(argv[3],L"--devices");
        const bool physics=argc==4&&!wcscmp(argv[3],L"--physics");
        require(argc==3||shots||devices||physics,"usage: editor_probe.exe path/to/LumaTiles.exe new-directory [--capture|--devices|--physics]");
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
        const auto exe=fs::absolute(argv[1]).lexically_normal();
        auto dir=fs::absolute(argv[2]).lexically_normal();
        if(dir.filename().empty())dir=dir.parent_path();
        require(fs::is_regular_file(exe)&&!_wcsicmp(exe.filename().c_str(),L"LumaTiles.exe"),"missing LumaTiles.exe");
        require(fs::create_directories(dir),"refusing existing test directory");
        logFile.open(dir/L"editor-probe.log");
        require(logFile.good(),"open editor probe log");
        if(devices)captureDevices(exe,dir);
        else if(physics)contactProbe(exe,dir,true);
        else exercise(exe,dir,shots);
        return 0;
    }catch(const winrt::hresult_error& e){
        note("FAIL WGC "+winrt::to_string(e.message()));
    }catch(const std::exception& e){
        note(std::string("FAIL ")+e.what());
    }
    return 1;
}

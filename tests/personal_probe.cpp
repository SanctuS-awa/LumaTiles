#include "EditorProbe.h"
#include "../src/widgets/FixedStacks.h"
#include "../src/widgets/PersonalModel.h"

// Only isolated, freshly created test folders. No desktop resolution,
// keyboard, cursor, real preferences or existing notes are touched.
int wmain(int argc,wchar_t** argv)try{
    const bool shots=argc==4&&!wcscmp(argv[3],L"--capture");
    require(argc==3||shots,"usage: personal_probe LumaTiles.exe new-directory [--capture]");
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
    const auto exe=fs::absolute(argv[1]),dir=fs::absolute(argv[2]);
    require(fs::is_regular_file(exe)&&!_wcsicmp(exe.filename().c_str(),L"LumaTiles.exe"),"missing LumaTiles.exe");
    require(fs::create_directories(dir),"refusing existing test directory");
    logFile.open(dir/L"personal.log");
    const auto album=dir/L"照片";
    require(fs::create_directory(album),"fresh album");
    const auto images=fs::path(LUMA_SOURCE)/L"docs/images";
    fs::copy_file(images/L"LumaTiles.png",album/L"1.png");
    fs::copy_file(images/L"rain.png",album/L"2.png");
    require(personal::storeText(dir/personal::albumFile,personal::pathLimit,album.wstring()),"test album path");
    State seed;
    for(auto& slot:seed.slots)slot.visible=false;
    seed.slots[0].visible=true;
    seed.tasks.push_back({L"独立的提醒事项"});
    seed.zoom=100;
    useFixedStacks(seed);
    auto& power=seed.stacks[seed.groupOf(5)];
    power.enabled=false;power.active=1;
    seed.slot(6).visible=true;
    require(saveState(dir,seed),"seed isolated layout");
    constexpr auto shelfTitle=L"LumaWidgets.Shelf.9",photosTitle=L"LumaWidgets.Photos.10",noteTitle=L"LumaWidgets.Note.11";
    constexpr auto sample=L"周末去看展\r\n带上相机和胶卷";
    {
        Child app(exe,dir);
        app.until("initial clock",[&]{return app.card(clockTitle)&&app.dock();});
        app.send(app.dock(),WM_COMMAND,100);
        auto button=[&](int id){
            HWND target{};
            app.until(("settings "+std::to_string(id)).c_str(),[&]{
                return app.settings()&&(target=GetDlgItem(app.settings(),id))&&
                    IsWindowVisible(target)&&IsWindowEnabled(target);
            });
            app.send(target,BM_CLICK);
        };
        button(1203);
        for(int i=0;i<3;++i){
            button(1460+i);
            app.expect("added standalone card from settings",[&](const State& s){
                return s.indexOf(Kind(7+i))==9+i&&s.slot(9+i).visible&&s.wideAt(9+i)==(i==0);
            });
        }
        button(1452);
        auto hasPreview=[&]{
            auto preview=GetDlgItem(app.settings(),1471);
            return preview&&INT_PTR(GetPropW(preview,L"PreviewKind"))==10;
        };
        app.until("note preview with actual renderer",hasPreview);
        button(1414);
        app.expect("change note width without changing shelf or photo",[](const State& s){
            return s.wideAt(11)&&s.wideAt(9)&&!s.wideAt(10);
        });
        if(shots)app.capture(L"settings-note.png");
        button(1413);
        button(1410);
        button(1403);button(1470);
        app.expect("accessory preference",[](const State& s){return s.accessoryPower;});
        const auto battery=app.card(L"LumaWidgets.Battery.6");
        require(battery!=nullptr,"retained pinned battery page");
        auto count=[&]{return int(INT_PTR(GetPropW(battery,L"AccessoryCount")))-1;};
        app.until("battery frame",[&]{return count()>=0;});
        for(int i=0;!count()&&i<32;++i)Sleep(100);
        note("Visible accessory readings: "+std::to_string(count()));
        button(1470);
        app.until("accessory information removed",[&]{return count()==0;});
        button(1470);
        app.send(app.settings(),WM_CLOSE);
        app.until("settings closed",[&]{return !app.settings();});
        HWND photo=app.card(photosTitle),shelf=app.card(shelfTitle),memo=app.card(noteTitle);
        require(photo&&memo&&shelf,"all new cards visible");
        require(!overlaps(app.body(memo),app.body(shelf))&&!overlaps(app.body(memo),app.body(photo))&&
                !overlaps(app.body(shelf),app.body(photo)),"separate card placements");
        app.until("async photo loaded",[&]{return INT_PTR(GetPropW(photo,L"PhotoReady"))==2;});
        Sleep(550);
        if(shots)window_probe::capture(app,photo,dir/L"photo.png");
        auto before=INT_PTR(GetPropW(photo,L"PhotoSequence"));
        app.tap(photo,125,80);
        app.until("next photo",[&]{return INT_PTR(GetPropW(photo,L"PhotoSequence"))>before;});
        app.tap(memo,70,80);
        app.until("inline note editor",[&]{return IsWindowVisible(GetDlgItem(memo,101));});
        require(app.send(GetDlgItem(memo,101),WM_SETTEXT,0,LPARAM(sample)),"enter note");
        if(shots){Sleep(120);window_probe::capture(app,memo,dir/L"note-entry.png");}
        app.tap(memo,144,24);
        app.until("inline editor closed on save",[&]{return !GetDlgItem(memo,101);});
        app.until("saved note",[&]{
            std::wstring content;
            return !GetDlgItem(memo,101)&&personal::readText(dir/personal::noteFile,personal::noteLimit,content)&&content==sample;
        });
        Sleep(520);
        if(shots){
            window_probe::capture(app,memo,dir/L"note.png");
            window_probe::capture(app,shelf,dir/L"shelf.png");
        }
        app.send(app.dock(),WM_COMMAND,246);
        app.expect("hide shelf only",[](const State& s){
            return !s.slot(9).visible&&s.slot(10).visible&&s.slot(11).visible&&s.tasks.size()==1;
        });
        app.close();
    }
    {
        Child app(exe,dir);
        app.until("restored photos and note",[&]{
            return app.card(noteTitle)&&GetPropW(app.card(photosTitle),L"PhotoReady")&&!app.card(shelfTitle);
        });
        auto memo=app.card(noteTitle);
        app.tap(memo,65,90);
        app.until("editing previous note",[&]{return IsWindowVisible(GetDlgItem(memo,101));});
        wchar_t text[128]{};
        app.send(GetDlgItem(memo,101),WM_GETTEXT,std::size(text),LPARAM(text));
        require(std::wstring_view(text)==sample,"note contents preserved across restart");
        app.send(GetDlgItem(memo,101),WM_SETTEXT,0,LPARAM(L"取消这次编辑"));
        app.tap(memo,113,24);
        app.until("cancelled",[&]{return !GetDlgItem(memo,101);});
        app.close();
        std::wstring saved;
        require(personal::readText(dir/personal::noteFile,personal::noteLimit,saved)&&saved==sample,"cancel preserves note");
    }
    note("PASS personal integration, save, relaunch and cancel");
    return 0;
}catch(const winrt::hresult_error& e){note("FAIL WGC "+winrt::to_string(e.message()));return 1;}
catch(const std::exception& e){note(std::string("FAIL ")+e.what());return 1;}

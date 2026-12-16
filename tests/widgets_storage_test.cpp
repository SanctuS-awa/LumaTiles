#include "Storage.h"
#include "TaskTint.h"
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <thread>

namespace fs = std::filesystem;
using namespace widgets;
#define REQUIRE(x) do { if (!(x)) { std::cerr << "Failed at " << __LINE__ << ": " #x "\n"; return 1; } } while (0)

// Frozen v1 payload, including its checksum. Two tasks and distinct display
// positions exercise the original three-slot field offsets independently of v2.
constexpr unsigned char v1[] = {
    0x4c, 0x4d, 0x57, 0x01, 0x55, 0x01, 0x01, 0x00, 0x01, 0x01, 0x02, 0x00, 0x4f, 0x5c, 0x31, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xe0, 0x3f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xd0, 0x3f,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00, 0x41, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xe8, 0x3f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xf0, 0x3f, 0x02, 0x00, 0x01, 0x02, 0x00, 0x05,
    0x96, 0xfb, 0x8b, 0x00, 0x03, 0x00, 0x41, 0x00, 0x42, 0x00, 0x43, 0x00, 0x31, 0xa3, 0x0c, 0x14,
};

int main() {
    const auto dir = fs::temp_directory_path() /
        (L"LumaWidgets-配置测试-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    REQUIRE(fs::create_directory(dir));
    State test;
    test.inkMode = 2;
    REQUIRE(!loadState(dir, test) && test.inkMode == 2);
    const auto live = dir / L"widgets.dat", backup = dir / L"widgets.bak";
    {
        std::ofstream first(live, std::ios::binary);
        REQUIRE(first.write(reinterpret_cast<const char*>(v1), sizeof v1));
    }
    State legacy;
    legacy.desktopHidden=true;
    legacy.tileGlass[0]=88;
    legacy.tileInk[4]=1;
    legacy.city = L"过期城市";
    legacy.longitude = -71;
    legacy.slots[3].placed = true;
    legacy.musicOnline = true;
    legacy.taskTint = 3;
    legacy.doubleWidth[int(Kind::Calendar)] = true;
    legacy.dates = {{2026,12,15,L"旧值"}};
    legacy.extras.emplace_back();
    legacy.stacks.push_back({{1,2}});
    legacy.profiles.push_back(legacy.capture(L"旧值"));
    legacy.slots[4].visible = false;
    REQUIRE(loadState(dir, legacy));
    REQUIRE(!legacy.desktopHidden&&legacy.tileGlass==State::inheritStyle&&legacy.tileInk==State::inheritStyle);
    REQUIRE(legacy.taskTint == 0);
    REQUIRE(legacy.doubleWidth == defaultWidths && legacy.dates.empty());
    REQUIRE(legacy.extras.empty() && legacy.profiles.empty() && legacy.stacks.empty());
    REQUIRE(!legacy.musicOnline && legacy.slots[4].visible && !legacy.slots[4].placed);
    REQUIRE(legacy.city.empty() && legacy.latitude == 0 && legacy.longitude == 0 && !legacy.slots[3].placed);
    REQUIRE(legacy.zoom == 85 && legacy.inkMode == 1 && legacy.digital && !legacy.locked);
    REQUIRE(legacy.slots[0].monitor == L"屏1" && legacy.slots[0].x == .5 && legacy.slots[0].y == .25);
    REQUIRE(!legacy.slots[1].visible && !legacy.slots[2].visible && legacy.slots[2].monitor == L"A");
    REQUIRE(legacy.tasks.size() == 2 && legacy.tasks[0].done && legacy.tasks[0].text == L"阅读");
    REQUIRE(!legacy.tasks[1].done && legacy.tasks[1].text == L"ABC");
    legacy.city = L"New York";
    legacy.latitude = 40.7128;
    legacy.longitude = -74.006;
    legacy.slots[3] = {false, true, L"天气屏", .3, .25};
    REQUIRE(saveState(dir, legacy) && fs::file_size(backup) == sizeof v1);
    {
        std::ifstream f(live, std::ios::binary);
        f.seekg(3);
        REQUIRE(f.get() == 2);
    }
    State upgraded;
    upgraded.taskTint = 2;
    REQUIRE(loadState(dir, upgraded));
    REQUIRE(upgraded.taskTint == 0);
    REQUIRE(upgraded.city == L"New York" && upgraded.latitude == legacy.latitude &&
            upgraded.longitude == legacy.longitude && upgraded.tasks[0].text == L"阅读");
    REQUIRE(!upgraded.slots[3].visible && upgraded.slots[3].placed &&
            upgraded.slots[3].monitor == L"天气屏" && upgraded.slots[3].x == .3);
    REQUIRE(!upgraded.musicOnline && upgraded.slots[4].visible && !upgraded.slots[4].placed);
    fs::resize_file(live, 8);
    REQUIRE(loadState(dir, upgraded) && upgraded.city.empty() && upgraded.tasks.size() == 2);
    REQUIRE(upgraded.zoom == 85 && upgraded.slots[2].monitor == L"A");
    // A v2 "hide all" must not be undone by adding a fifth card.
    State hidden;
    for (auto& slot : hidden.slots) slot.visible = false;
    REQUIRE(saveState(dir, hidden));
    {
        std::ifstream f(live, std::ios::binary);
        f.seekg(3);
        REQUIRE(f.get() == 2);
    }
    REQUIRE(loadState(dir, upgraded));
    for (const auto& slot : upgraded.slots) REQUIRE(!slot.visible);
    hidden.slots[4].visible = true; // Only the music card is visible.
    REQUIRE(saveState(dir, hidden) && loadState(dir, upgraded));
    REQUIRE(upgraded.slots[4].visible && !upgraded.slots[0].visible && !upgraded.musicOnline);
    State linked;
    linked.musicOnline = true;
    upgraded.taskTint = 1;
    REQUIRE(saveState(dir, linked) && loadState(dir, upgraded) && upgraded.musicOnline);
    REQUIRE(upgraded.taskTint == 0);
    {
        std::ifstream f(live, std::ios::binary);
        f.seekg(3);
        REQUIRE(f.get() == 3);
    }
    // New tint choices round-trip alongside online matching, and reverting
    // to the default restores the exact previous record format.
    for(int i=1;i<taskTintCount;++i){
        linked.taskTint=i;
        REQUIRE(saveState(dir,linked)&&loadState(dir,upgraded));
        REQUIRE(upgraded.taskTint==i&&upgraded.musicOnline);
        std::ifstream f(live,std::ios::binary);
        f.seekg(3);
        REQUIRE(f.get()==4);
    }
    for(int invalid:{-1,taskTintCount,256}){
        linked.taskTint=invalid;
        REQUIRE(!saveState(dir,linked));
        REQUIRE(loadState(dir,upgraded)&&upgraded.taskTint==taskTintCount-1);
    }
    // v5 adds independent widths and a separate list of special dates. A
    // previous record has no dates, even when loaded into a populated State.
    State custom = linked;
    custom.taskTint = 1;
    custom.tasks = {{L"提醒事项",true}};
    custom.dates = {{2028,2,29,L"纪念日"}, {2028,2,29,L"音乐会 🎵"}, {2029,1,1,L"元旦"}};
    for (unsigned mask=0;mask<8;++mask) {
        for (int i=0;i<3;++i) custom.doubleWidth[i+1]=(mask&(1<<i))!=0;
        REQUIRE(saveState(dir,custom)&&loadState(dir,upgraded));
        REQUIRE(upgraded.doubleWidth==custom.doubleWidth&&upgraded.dates==custom.dates);
        REQUIRE(!upgraded.isWide(Kind::Clock)&&upgraded.isWide(Kind::Music));
        REQUIRE(upgraded.tasks.size()==1&&upgraded.tasks[0].done&&upgraded.tasks[0].text==L"提醒事项");
        REQUIRE(upgraded.taskTint==1&&upgraded.musicOnline);
        std::ifstream f(live,std::ios::binary);
        f.seekg(3);
        REQUIRE(f.get()==5);
    }
    REQUIRE(validDate(1601,1,1)&&validDate(2000,2,29)&&validDate(9999,12,31));
    REQUIRE(!validDate(1600,12,31)&&!validDate(10000,1,1)&&!validDate(2100,2,29));
    REQUIRE(!validDate(2000,0,1)&&!validDate(2025,4,31)&&!validDate(2025,1,0));
    custom.dates = {{2026,2,29,L"无效闰日"}};
    REQUIRE(!saveState(dir,custom));
    custom.dates = {{2028,2,29,L"　 "}};
    REQUIRE(!saveState(dir,custom));
    custom.dates[0].title=std::wstring(maxDateTitle+1,L'测');
    REQUIRE(!saveState(dir,custom));
    custom.dates[0].title=L"断\n行";
    REQUIRE(!saveState(dir,custom));
    custom.dates.assign(maxDates,{2028,2,29,std::wstring(maxDateTitle,L'测')});
    custom.tasks.assign(128,{std::wstring(120,L'事'),false});
    REQUIRE(saveState(dir,custom)&&loadState(dir,upgraded)&&upgraded.dates==custom.dates);
    custom.dates.push_back({2028,3,1,L"超出限制"});
    REQUIRE(!saveState(dir,custom));
    custom.dates.clear();
    custom.taskTint=0;
    REQUIRE(saveState(dir,custom)&&loadState(dir,upgraded));
    REQUIRE(upgraded.dates.empty()&&upgraded.doubleWidth==custom.doubleWidth&&upgraded.taskTint==0);
    custom.doubleWidth[0]=true;
    custom.doubleWidth[4]=false;
    REQUIRE(!custom.isWide(Kind::Clock)&&custom.isWide(Kind::Music)&&!saveState(dir,custom));
    linked.taskTint=0;
    REQUIRE(saveState(dir,linked)&&loadState(dir,upgraded)&&upgraded.taskTint==0);
    REQUIRE(upgraded.dates.empty()&&upgraded.doubleWidth==defaultWidths);
    {
        std::ifstream f(live,std::ios::binary);
        f.seekg(3);
        REQUIRE(f.get()==3);
    }
    linked.musicOnline = false;
    linked.slots[4].visible = false; // Hide music independently and opt back out.
    REQUIRE(saveState(dir, linked) && loadState(dir, upgraded));
    REQUIRE(upgraded.slots[3].visible && !upgraded.slots[4].visible && !upgraded.musicOnline);
    linked.slots[4].x = std::numeric_limits<double>::quiet_NaN();
    REQUIRE(!saveState(dir, linked));
    State edge;
    edge.city = L"赤道";
    REQUIRE(saveState(dir, edge) && loadState(dir, upgraded));
    REQUIRE(upgraded.city == edge.city && upgraded.latitude == 0 && upgraded.longitude == 0);
    edge.city.assign(48, L'城');
    edge.latitude = -90; edge.longitude = 180;
    REQUIRE(saveState(dir, edge) && loadState(dir, upgraded) && upgraded.city.size() == 48);
    edge.latitude = 90; edge.longitude = -180;
    REQUIRE(saveState(dir, edge) && loadState(dir, upgraded) && upgraded.longitude == -180);
    edge.city += L"市";
    REQUIRE(!saveState(dir, edge));
    edge.city = L"   ";
    REQUIRE(!saveState(dir, edge));
    edge.city = L"上海";
    edge.longitude = 181;
    REQUIRE(!saveState(dir, edge));
    edge.longitude = 0; edge.latitude = -90.001;
    REQUIRE(!saveState(dir, edge));
    edge.latitude = std::numeric_limits<double>::quiet_NaN();
    REQUIRE(!saveState(dir, edge));
    edge.latitude = 0; edge.longitude = std::numeric_limits<double>::infinity();
    REQUIRE(!saveState(dir, edge));
    test.tasks = {{L"下午三点买牛奶 🍶", false}, {L"中文 & English", true}};
    test.city = L"上海"; test.latitude = 31.2; test.longitude = 121.5;
    test.musicOnline = true;
    test.taskTint = 1;
    test.slots[4] = {true, true, L"音乐屏", .125, .875};
    test.slots[0] = {false, true, L"\\\\.\\DISPLAY2", .75, .1};
    test.digital = test.locked = true;
    // The existing byte field stores the exact requested percentage. All
    // prior presets and every intermediate value must survive a restart.
    for (int percent = 75; percent <= 130; ++percent) {
        test.zoom = percent;
        State saved;
        REQUIRE(saveState(dir, test) && loadState(dir, saved));
        REQUIRE(saved.zoom == percent && saved.locked && saved.digital && saved.inkMode == 2);
        REQUIRE(saved.musicOnline && saved.slots[4].monitor == L"音乐屏" && saved.slots[4].placed);
        REQUIRE(saved.taskTint == 1);
        REQUIRE(saved.slots[4].visible && saved.slots[4].x == .125 && saved.slots[4].y == .875);
        REQUIRE(saved.city == test.city && saved.latitude == test.latitude && saved.longitude == test.longitude);
        REQUIRE(!saved.slots[0].visible && saved.slots[0].placed && saved.slots[0].monitor == test.slots[0].monitor);
        REQUIRE(saved.slots[0].x == test.slots[0].x && saved.slots[0].y == test.slots[0].y);
        REQUIRE(saved.tasks.size() == 2 && saved.tasks[0].text == test.tasks[0].text && saved.tasks[1].done);
    }
    for (int invalid : {-1, 74, 131, 256+85}) {
        test.zoom = invalid;
        REQUIRE(!saveState(dir, test));
        State retained;
        REQUIRE(loadState(dir, retained) && retained.zoom == 130);
    }
    test.zoom = 115;
    REQUIRE(saveState(dir, test));
    State parsed;
    REQUIRE(loadState(dir, parsed));
    REQUIRE(parsed.inkMode == 2 && parsed.zoom == 115 && parsed.digital && parsed.locked);
    REQUIRE(!parsed.slots[0].visible && parsed.slots[0].placed);
    REQUIRE(parsed.slots[0].monitor == test.slots[0].monitor && parsed.slots[0].x == .75);
    REQUIRE(parsed.tasks.size() == 2 && parsed.tasks[0].text == test.tasks[0].text && parsed.tasks[1].done);
    State newer;
    newer.tasks.assign(128, Task{std::wstring(120, L'临'), true});
    REQUIRE(saveState(dir, newer));
    REQUIRE(loadState(dir, parsed) && parsed.tasks.size() == 128 && parsed.tasks[127].text.size() == 120);
    newer.tasks.push_back({L"超出限制"});
    REQUIRE(!saveState(dir, newer));
    newer.tasks.resize(1);
    newer.tasks[0].text += L"额";
    REQUIRE(!saveState(dir, newer));
    newer.tasks.clear();
    newer.slots[1].y = std::numeric_limits<double>::quiet_NaN();
    REQUIRE(!saveState(dir, newer));
    // A flipped byte, a short write, then both versions invalid.
    {
        std::fstream damaged(live, std::ios::binary | std::ios::in | std::ios::out);
        damaged.seekp(5);
        damaged.put(char(1));
        REQUIRE(damaged);
    }
    REQUIRE(loadState(dir, parsed) && parsed.tasks.size() == 2 && parsed.inkMode == 2);
    REQUIRE(parsed.musicOnline && parsed.slots[4].monitor == L"音乐屏");
    REQUIRE(parsed.taskTint == 1);
    REQUIRE(parsed.city == test.city && parsed.latitude == test.latitude && parsed.longitude == test.longitude);
    REQUIRE(saveState(dir, State{}));
    fs::resize_file(live, 4);
    REQUIRE(loadState(dir, parsed) && parsed.tasks.size() == 2 && parsed.zoom == 115);
    fs::resize_file(backup, 0);
    REQUIRE(!loadState(dir, parsed) && parsed.tasks.size() == 2);
    // V6 saves the current instances and named layouts separately. Applying a
    // saved layout must never rewind the user's calendar, checklist or consent.
    State editor = test;
    editor.doubleWidth[1]=true;
    editor.dates={{2028,3,2,L"搬家"}};
    REQUIRE(saveState(dir,editor));
    const auto v5Length=fs::file_size(live);
    const auto old=editor.capture(L"日常");
    editor.profiles.push_back(old);
    editor.extras={
        {Kind::Weather,{true,true,L"屏 2",.75,.4},false,false,L"广州",23.13,113.26},
        {Kind::Clock,{false,true,L"屏 2",.1,.8},false,true},
        {Kind::Music,{},true},
        {Kind::Calendar,{},false},
        {Kind::Tasks,{},true}
    };
    editor.slot(cardCount+3).monitor=L"第二屏";
    editor.digital=editor.locked=false;
    editor.zoom=95;
    editor.doubleWidth[2]=false;
    editor.city=L"北京";editor.latitude=39.90;editor.longitude=116.4;
    const auto second=editor.capture(L"旅行 🌆");
    editor.profiles.push_back(second);
    editor.slot(cardCount).x=.25;
    for(auto& slot:editor.slots)slot.visible=false;
    REQUIRE(editor.anyVisible());
    for(auto& e:editor.extras)e.slot.visible=false;
    REQUIRE(!editor.anyVisible());
    editor.slot(cardCount).visible=true;
    REQUIRE(editor.anyVisible());
    REQUIRE(saveState(dir,editor)&&fs::file_size(backup)==v5Length);
    {
        std::ifstream f(live,std::ios::binary);
        f.seekg(3);
        REQUIRE(f.get()==6);
    }
    REQUIRE(loadState(dir,parsed)&&parsed.profiles==editor.profiles&&parsed.extras==editor.extras);
    const State& loaded=parsed;
    REQUIRE(loaded.slot(0)==editor.slots[0] && loaded.slot(cardCount).x==.25);
    REQUIRE(loaded.slot(cardCount+3).monitor==L"第二屏");
    REQUIRE(loaded.profiles[1].extras[0].slot.x==.75);
    parsed.musicOnline=false;
    parsed.inkMode=1;
    parsed.taskTint=0;
    parsed.tasks={{L"最新待办",true}};
    parsed.dates={{2031,2,1,L"生日"}};
    parsed.apply(parsed.profiles[0]);
    REQUIRE(parsed.capture(old.name)==old && parsed.profiles.size()==2);
    parsed.apply(parsed.profiles[1]);
    REQUIRE(parsed.capture(second.name)==second && parsed.profiles==editor.profiles);
    REQUIRE(!parsed.musicOnline && parsed.inkMode==1 && parsed.taskTint==0);
    REQUIRE(parsed.tasks.size()==1 && parsed.tasks.front().text==L"最新待办" && parsed.tasks.front().done);
    REQUIRE(parsed.dates.size()==1 && parsed.dates.front().title==L"生日");
    // The first edited record still has a recoverable v5 backup.
    fs::resize_file(live,fs::file_size(live)-1);
    REQUIRE(loadState(dir,parsed)&&parsed.profiles.empty()&&parsed.extras.empty());
    REQUIRE(parsed.capture(old.name)==old && parsed.dates==editor.dates);
    // An instance-only and a profiles-only configuration both need v6.
    State one=editor;
    one.profiles.clear();
    REQUIRE(saveState(dir,one)&&loadState(dir,parsed)&&parsed.extras==one.extras&&parsed.profiles.empty());
    one.extras.clear();
    one.profiles=editor.profiles;
    REQUIRE(saveState(dir,one)&&loadState(dir,parsed)&&parsed.extras.empty()&&parsed.profiles==one.profiles);
    auto rejected=[&](auto change){
        auto bad=editor;
        change(bad);
        return !saveState(dir,bad);
    };
    REQUIRE(rejected([](State& s){s.extras.resize(maxCards-cardCount+1);}));
    REQUIRE(rejected([](State& s){s.extras[0].kind=Kind(256);}));
    REQUIRE(rejected([](State& s){s.extras[0].longitude=-181;}));
    REQUIRE(rejected([](State& s){s.extras[0].city=L"\n杭州";}));
    REQUIRE(rejected([](State& s){s.extras[1].wideCard=true;}));
    REQUIRE(rejected([](State& s){s.extras[2].wideCard=false;}));
    REQUIRE(rejected([](State& s){s.profiles.resize(maxProfiles+1,s.profiles.back());}));
    REQUIRE(rejected([](State& s){s.profiles[0].name=L"　 ";}));
    REQUIRE(rejected([](State& s){s.profiles[0].name.assign(maxProfileName+1,L'长');}));
    REQUIRE(rejected([](State& s){s.profiles[0].zoom=255;}));
    REQUIRE(rejected([](State& s){s.profiles[1].extras[0].slot.x=std::numeric_limits<double>::quiet_NaN();}));
    REQUIRE(loadState(dir,parsed)&&parsed.profiles==one.profiles&&parsed.extras.empty());
    // Worst-case UTF-16 data must round-trip within the allocation bound.
    State full;
    full.tasks.assign(128,{std::wstring(120,L'事'),false});
    full.dates.assign(maxDates,{2028,2,29,std::wstring(maxDateTitle,L'日')});
    full.city.assign(48,L'城');
    for(auto& slot:full.slots)slot.monitor.assign(256,L'屏');
    full.extras.assign(maxCards-cardCount,Extra{Kind::Weather,full.slots[0],true,false,full.city,0,0});
    for(int i=0;i<maxProfiles;++i)
        full.profiles.push_back(full.capture(std::wstring(maxProfileName,wchar_t(L'甲'+i))));
    REQUIRE(saveState(dir,full)&&loadState(dir,parsed)&&parsed.profiles==full.profiles);
    REQUIRE(parsed.tasks.size()==128&&parsed.dates==full.dates&&parsed.extras==full.extras);
    // Damaging the last byte of a full desktop recovers the previous v6.
    {
        std::fstream file(live,std::ios::binary|std::ios::in|std::ios::out);
        file.seekp(-5,std::ios::end);
        file.put(1);
        REQUIRE(file);
    }
    REQUIRE(loadState(dir,parsed)&&parsed.profiles==one.profiles&&parsed.extras.empty());
    // v7 changes the allowed kind IDs, not the original five slots. Check
    // both kinds independently, together and in a non-active profile only.
    const Extra systemCard{Kind::System,{true,true,L"主屏",.25,.75},true};
    const Extra battery{Kind::Battery,{false,true,L"副屏",.92,.08},false};
    for(int mask:{1,2,3})for(bool historyOnly:{false,true}){
        State telemetry=one;
        if(mask&1)telemetry.extras.push_back(systemCard);
        if(mask&2)telemetry.extras.push_back(battery);
        if(historyOnly){
            telemetry.profiles.push_back(telemetry.capture(L"设备状态"));
            telemetry.extras.clear();
        }
        REQUIRE(saveState(dir,telemetry)&&loadState(dir,parsed));
        REQUIRE(parsed.extras==telemetry.extras&&parsed.profiles==telemetry.profiles);
        REQUIRE(parsed.slots==telemetry.slots&&parsed.doubleWidth==telemetry.doubleWidth);
        std::ifstream input(live,std::ios::binary);
        using ByteReader=std::istreambuf_iterator<char>;
        std::vector<unsigned char> data(ByteReader{input},ByteReader{});
        input.close();
        REQUIRE(data.size()>=8&&data[3]==7);
        // Make an otherwise well-formed, checksum-valid v6 file. A v6
        // decoder must reject IDs 5 and 6 in either instance list.
        data[3]=6;
        uint32_t hash=2166136261u;
        for(size_t i=0;i<data.size()-sizeof(hash);++i)hash=(hash^data[i])*16777619u;
        std::memcpy(data.data()+data.size()-sizeof(hash),&hash,sizeof(hash));
        {
            std::ofstream file(live,std::ios::binary|std::ios::trunc);
            REQUIRE(file.write(reinterpret_cast<const char*>(data.data()),std::streamsize(data.size())));
        }
        fs::resize_file(backup,0);
        parsed=one;
        REQUIRE(!loadState(dir,parsed)&&parsed.profiles==one.profiles&&parsed.extras.empty());
        REQUIRE(saveState(dir,one)&&loadState(dir,parsed));
        std::ifstream reverted(live,std::ios::binary);
        reverted.seekg(3);
        REQUIRE(reverted.get()==6);
    }
    // v8 persists page order and active offsets for each layout. A stack
    // containing only the original calendar and tasks needs no extra cards.
    auto versionByte = [&]{
        std::ifstream f(live,std::ios::binary);
        f.seekg(3);
        return f.get();
    };
    State agenda;
    REQUIRE(!acceptsStack(agenda,{1,2}));
    agenda.doubleWidth[1]=true;
    agenda.slot(2).visible=false;
    agenda.stacks={{{2,1},1,false}};
    REQUIRE(acceptsStack(agenda,{1,2})&&acceptsStack(agenda,{2,1}));
    REQUIRE(saveState(dir,agenda)&&versionByte()==8&&loadState(dir,parsed));
    REQUIRE(parsed.stacks==agenda.stacks&&parsed.slot(1).visible&&!parsed.slot(2).visible);
    REQUIRE(parsed.extras.empty()&&parsed.profiles.empty());
    REQUIRE(parsed.stacked(1)&&parsed.stacked(2)&&parsed.stacks.front().separated.empty());
    // Preserve the raw v9 slots for migration before selecting one top page.
    State split=agenda;
    split.stacks[0].enabled=false;
    split.slot(2)={true,true,L"另一屏",.375,.75};
    REQUIRE(saveState(dir,split)&&versionByte()==9&&loadState(dir,parsed));
    REQUIRE(parsed.capture(L"")==split.capture(L""));
    REQUIRE(!parsed.stacked(1)&&parsed.groupOf(1)==0&&parsed.groupOf(2)==0);
    // Alter the two new flags and repair the checksum. Reject invalid flags,
    // truncated saved positions and an enabled group with two visible pages.
    {
        std::ifstream input(live,std::ios::binary);
        using It=std::istreambuf_iterator<char>;
        const std::vector<unsigned char> bytes(It{input},It{});
        input.close();
        REQUIRE(bytes.size()>6);
        for(int offset:{6,5})for(int value:{1,255}){
            auto invalid=bytes;
            invalid[invalid.size()-offset]=static_cast<unsigned char>(value);
            uint32_t hash=2166136261u;
            for(size_t i=0;i<invalid.size()-sizeof(hash);++i)hash=(hash^invalid[i])*16777619u;
            std::memcpy(invalid.data()+invalid.size()-sizeof(hash),&hash,sizeof(hash));
            std::ofstream file(live,std::ios::binary|std::ios::trunc);
            REQUIRE(file.write(reinterpret_cast<const char*>(invalid.data()),std::streamsize(invalid.size())));
            file.close();
            REQUIRE(loadState(dir,parsed)&&parsed.capture(L"")==agenda.capture(L""));
        }
    }
    State joined=agenda;
    joined.stacks[0].separated={split.slot(2),split.slot(1)};
    REQUIRE(saveState(dir,joined)&&versionByte()==9&&loadState(dir,parsed));
    REQUIRE(parsed.stacked(1)&&parsed.capture(L"")==joined.capture(L""));
    State onlyProfile=agenda;
    onlyProfile.profiles.push_back(split.capture(L"单独摆放"));
    REQUIRE(saveState(dir,onlyProfile)&&versionByte()==9&&loadState(dir,parsed));
    REQUIRE(parsed.stacked(1)&&parsed.profiles==onlyProfile.profiles);
    onlyProfile.profiles[0]=joined.capture(L"已合并");
    REQUIRE(saveState(dir,onlyProfile)&&versionByte()==9&&loadState(dir,parsed));
    REQUIRE(parsed.profiles==onlyProfile.profiles);
    onlyProfile.profiles[0].stacks[0].separated[0].y=-.5;
    REQUIRE(!saveState(dir,onlyProfile));
    joined.stacks[0].separated.pop_back();
    REQUIRE(!saveState(dir,joined));
    split.doubleWidth[1]=false;
    REQUIRE(!saveState(dir,split)); // Both members still share a size.
    // v10 stores removals by page order, not by card ID. Here page 0 is
    // Tasks (card 2) and page 1 is Calendar (card 1).
    State pinned=agenda;
    pinned.stacks[0].enabled=false;
    pinned.stacks[0].removed=1;
    REQUIRE(saveState(dir,pinned)&&versionByte()==10&&loadState(dir,parsed));
    REQUIRE(parsed.capture(L"")==pinned.capture(L""));
    REQUIRE(!parsed.stacks[0].included(0)&&parsed.stacks[0].included(1)&&parsed.slot(1).visible);
    State savedOnly=agenda;
    savedOnly.profiles.push_back(pinned.capture(L"只留日历"));
    REQUIRE(saveState(dir,savedOnly)&&versionByte()==10&&loadState(dir,parsed));
    REQUIRE(parsed.capture(L"")==agenda.capture(L"")&&parsed.profiles==savedOnly.profiles);
    savedOnly.profiles[0].stacks[0].removed=4;
    REQUIRE(!saveState(dir,savedOnly)); // Bit outside the pair.
    pinned.stacks[0].removed=3;
    REQUIRE(!saveState(dir,pinned)); // Cannot show a removed page.
    pinned.slot(1).visible=false;
    REQUIRE(saveState(dir,pinned)&&versionByte()==10&&loadState(dir,parsed));
    REQUIRE(parsed.capture(L"")==pinned.capture(L"")&&parsed.stacks[0].pageCount()==0);
    pinned.stacks[0].removed=2;
    REQUIRE(!saveState(dir,pinned)); // A remaining page must be the selected one.
    pinned.stacks[0].removed=1;
    pinned.slot(2).visible=true;
    REQUIRE(!saveState(dir,pinned)); // A disabled stack cannot reveal a removed page.
    // Global visibility and style are not part of named layouts. Only
    // non-default values require v11 when no timer page exists.
    State preferences=agenda;
    const auto snapshot=preferences.capture(L"常用");
    preferences.desktopHidden=true;
    REQUIRE(preferences.anyVisible()&&preferences.capture(snapshot.name)==snapshot);
    REQUIRE(saveState(dir,preferences)&&versionByte()==11&&loadState(dir,parsed));
    REQUIRE(parsed.desktopHidden&&parsed.capture(snapshot.name)==snapshot);
    preferences.desktopHidden=false;
    preferences.tileInk[int(Kind::Clock)]=0;
    REQUIRE(saveState(dir,preferences)&&versionByte()==11&&loadState(dir,parsed));
    REQUIRE(!parsed.desktopHidden&&parsed.tileInk==preferences.tileInk&&parsed.tileGlass==State::inheritStyle);
    preferences.tileInk=State::inheritStyle;
    preferences.tileGlass[int(Kind::Weather)]=0;
    REQUIRE(saveState(dir,preferences)&&versionByte()==11&&loadState(dir,parsed));
    REQUIRE(parsed.tileInk==State::inheritStyle&&parsed.tileGlass==preferences.tileGlass);
    preferences.desktopHidden=true;
    preferences.tileGlass[int(Kind::System)]=100;
    preferences.tileInk[int(Kind::Battery)]=2;
    preferences.profiles={snapshot};
    REQUIRE(saveState(dir,preferences)&&versionByte()==11&&loadState(dir,parsed));
    parsed.apply(parsed.profiles.front());
    REQUIRE(parsed.desktopHidden&&parsed.tileGlass==preferences.tileGlass&&parsed.tileInk==preferences.tileInk);
    REQUIRE(parsed.capture(snapshot.name)==snapshot&&parsed.anyVisible());
    REQUIRE(!parsed.accessoryPower&&parsed.indexOf(Kind::Photos)==-1&&parsed.tileGlass[9]==-1);
    for (int invalid : {-2,101,256}) {
        State bad=preferences;
        bad.tileGlass[0]=invalid;
        REQUIRE(!saveState(dir,bad));
    }
    for (int invalid : {-2,3,256}) {
        State bad=preferences;
        bad.tileInk[0]=invalid;
        REQUIRE(!saveState(dir,bad));
    }
    // A valid checksum cannot make malformed booleans or style values
    // acceptable. Fall back to the previous weather override.
    {
        std::ifstream input(live,std::ios::binary);
        using It=std::istreambuf_iterator<char>;
        const std::vector<unsigned char> bytes(It{input},It{});
        input.close();
        REQUIRE(bytes.size()>19);
        for(int offset:{19,18,17}){
            auto damaged=bytes;
            damaged[damaged.size()-offset]=254;
            uint32_t hash=2166136261u;
            for(size_t i=0;i<damaged.size()-sizeof(hash);++i)hash=(hash^damaged[i])*16777619u;
            std::memcpy(damaged.data()+damaged.size()-sizeof(hash),&hash,sizeof(hash));
            std::ofstream file(live,std::ios::binary|std::ios::trunc);
            REQUIRE(file.write(reinterpret_cast<const char*>(damaged.data()),std::streamsize(damaged.size())));
            file.close();
            REQUIRE(loadState(dir,parsed)&&!parsed.desktopHidden&&parsed.tileGlass[int(Kind::Weather)]==0);
        }
    }
    REQUIRE(saveState(dir,agenda)&&versionByte()==8&&loadState(dir,parsed));
    REQUIRE(!parsed.desktopHidden&&parsed.tileGlass==State::inheritStyle&&parsed.tileInk==State::inheritStyle);

    State personal=preferences;
    personal.accessoryPower=true;
    REQUIRE(saveState(dir,personal)&&versionByte()==12&&loadState(dir,parsed)&&parsed.accessoryPower);
    REQUIRE(!parsed.musicCover);
    personal.musicCover=true;
    const auto savedLayout=personal.capture(L"布局");
    REQUIRE(saveState(dir,personal)&&versionByte()==13&&loadState(dir,parsed));
    REQUIRE(parsed.musicCover&&parsed.accessoryPower&&parsed.musicOnline==personal.musicOnline);
    parsed.apply(savedLayout);
    REQUIRE(parsed.musicCover&&parsed.capture(savedLayout.name)==savedLayout);
    personal.musicCover=false;
    REQUIRE(saveState(dir,personal)&&versionByte()==12&&loadState(dir,parsed)&&!parsed.musicCover);
    personal.accessoryPower=false;
    personal.tileInk[8]=1;
    REQUIRE(saveState(dir,personal)&&versionByte()==12&&loadState(dir,parsed)&&parsed.tileInk[8]==1);
    personal.tileInk[8]=-1;
    personal.extras.push_back({Kind::Shelf,Slot{true,true,L"左屏",.5,.25},true});
    personal.extras.push_back({Kind::Photos,Slot{false}});
    personal.extras.push_back({Kind::Note});
    personal.profiles.push_back(personal.capture(L"相片与便签"));
    REQUIRE(saveState(dir,personal)&&versionByte()==12&&loadState(dir,parsed));
    REQUIRE(parsed.capture(L"")==personal.capture(L"")&&parsed.profiles==personal.profiles);
    REQUIRE(parsed.isWide(Kind::Shelf)&&!parsed.isWide(Kind::Note)&&!parsed.slot(parsed.indexOf(Kind::Photos)).visible);
    personal.extras.push_back({Kind::Shelf});
    REQUIRE(!saveState(dir,personal));
    personal.extras.clear();
    REQUIRE(saveState(dir,personal)&&versionByte()==12&&loadState(dir,parsed)&&parsed.profiles==personal.profiles);
    // An archived timer alone requires the new version. Its counter is
    // separate from the page and never serialized here.
    State timed=agenda;
    timed.extras={systemCard,battery,{Kind::Clock,{false},false,true},
                   {Kind::Weather,{false},true},{Kind::Clock,{true}}};
    timed.slot(0).visible=false;
    timed.stacks.push_back({{0,7,9},2,false});
    REQUIRE(timed.countdownAt(9)&&acceptsStack(timed,{0,7,9}));
    REQUIRE(!acceptsStack(timed,{0,9,7})&&!acceptsStack(timed,{0,7,8}));
    REQUIRE(saveState(dir,timed)&&versionByte()==11&&loadState(dir,parsed));
    REQUIRE(parsed.capture(L"")==timed.capture(L"")&&parsed.countdownAt(9));
    State timerOnly=agenda;
    timerOnly.profiles.push_back(timed.capture(L"倒计时"));
    REQUIRE(saveState(dir,timerOnly)&&versionByte()==11&&loadState(dir,parsed));
    REQUIRE(parsed.profiles==timerOnly.profiles&&!parsed.countdownAt(9));
    timed.extras.back().digital=true;
    REQUIRE(!saveState(dir,timed));
    agenda.stacks.clear();
    REQUIRE(saveState(dir,agenda)&&versionByte()==5&&loadState(dir,parsed)&&parsed.stacks.empty());

    State mixed;
    mixed.extras={systemCard,battery,{Kind::Weather,{false},true,false,L"New York"},
                  {Kind::Weather,{false},true},{Kind::Clock,{},false,true}};
    REQUIRE(mixed.kindAt(1)==Kind::Calendar&&mixed.kindAt(6)==Kind::Battery);
    REQUIRE(mixed.wideAt(5)&&!mixed.wideAt(6)&&!acceptsStack(mixed,{5,6}));
    mixed.extras[1].wideCard=true;
    mixed.doubleWidth[2]=false;
    REQUIRE(acceptsStack(mixed,{6,5})&&acceptsStack(mixed,{5,6}));
    REQUIRE(acceptsStack(mixed,{3,7,8})&&acceptsStack(mixed,{8,3})); // Empty preset pages.
    REQUIRE(acceptsStack(mixed,{0,9})&&acceptsStack(mixed,{9,0}));
    REQUIRE(!acceptsStack(mixed,{})&&!acceptsStack(mixed,{3})&&!acceptsStack(mixed,{7,7}));
    REQUIRE(!acceptsStack(mixed,{-1,1})&&!acceptsStack(mixed,{3,10})&&!acceptsStack(mixed,{3,256}));
    REQUIRE(!acceptsStack(mixed,{4,3})&&!acceptsStack(mixed,{0,1})&&!acceptsStack(mixed,{5,6,7}));
    mixed.city=L"new york";
    REQUIRE(!acceptsStack(mixed,{3,7,8}));
    mixed.city=L"北京";
    mixed.slot(0).visible=mixed.slot(2).visible=false;
    mixed.stacks={{{5,6},0,true},{{2,1},1,false},{{7,3,8},1,false},{{0,9},1,false}};
    mixed.profiles.push_back(mixed.capture(L"全部叠放"));
    mixed.slot(5).visible=false; // Hidden stack retains its current page.
    mixed.stacks[2]={{3,8,7},0,false};
    REQUIRE(saveState(dir,mixed)&&versionByte()==8&&loadState(dir,parsed));
    REQUIRE(parsed.capture(L"")==mixed.capture(L"")&&parsed.profiles==mixed.profiles);
    REQUIRE(parsed.stackOf(6)==0&&parsed.stackOf(2)==1&&parsed.stackOf(3)==2&&parsed.stackOf(9)==3);
    REQUIRE(parsed.stackOf(4)==-1&&!parsed.slot(5).visible&&!parsed.slot(6).visible);
    parsed.tasks={{L"独立的待办",false}};
    parsed.apply(parsed.profiles.front());
    REQUIRE(parsed.capture(L"全部叠放")==mixed.profiles.front()&&parsed.tasks.size()==1);
    auto invalidStack=[&](auto change){
        State bad=mixed;
        change(bad);
        return !saveState(dir,bad);
    };
    REQUIRE(invalidStack([](State& s){s.stacks[0].active=-1;}));
    REQUIRE(invalidStack([](State& s){s.stacks[0].active=2;}));
    REQUIRE(invalidStack([](State& s){s.stacks[0].members.clear();}));
    REQUIRE(invalidStack([](State& s){s.stacks[1].members[0]=maxCards;}));
    REQUIRE(invalidStack([](State& s){s.stacks.push_back({{6,5}});}));
    REQUIRE(invalidStack([](State& s){s.slot(0).visible=true;}));
    REQUIRE(invalidStack([](State& s){s.digital=true;}));
    REQUIRE(invalidStack([](State& s){s.extras[3].city=s.city;}));
    REQUIRE(invalidStack([](State& s){s.profiles[0].stacks[1].members={4,1};}));
    REQUIRE(invalidStack([](State& s){s.profiles[0].extras[1].slot.visible=true;}));
    REQUIRE(loadState(dir,parsed)&&parsed.stacks==mixed.stacks);
    State archived;
    archived.profiles=mixed.profiles;
    REQUIRE(saveState(dir,archived)&&versionByte()==8&&loadState(dir,parsed));
    REQUIRE(parsed.stacks.empty()&&parsed.profiles==mixed.profiles);
    // Valid checksum but invalid page count, active page, flag or card ID
    // in the final profile. Each read should recover the previous desktop.
    {
        std::ifstream input(live,std::ios::binary);
        using It=std::istreambuf_iterator<char>;
        const std::vector<unsigned char> bytes(It{input},It{});
        input.close();
        REQUIRE(bytes.size()>9);
        for(int offset:{9,8,7,5}){
            auto corrupted=bytes;
            corrupted[corrupted.size()-offset]=255;
            uint32_t hash=2166136261u;
            for(size_t i=0;i<corrupted.size()-sizeof(hash);++i)hash=(hash^corrupted[i])*16777619u;
            std::memcpy(corrupted.data()+corrupted.size()-sizeof(hash),&hash,sizeof(hash));
            std::ofstream file(live,std::ios::binary|std::ios::trunc);
            REQUIRE(file.write(reinterpret_cast<const char*>(corrupted.data()),std::streamsize(corrupted.size())));
            file.close();
            REQUIRE(loadState(dir,parsed)&&parsed.stacks==mixed.stacks);
        }
    }
    // Full-length monitor names for live and remembered positions, plus
    // the maximum shared task and date data, can exceed the v8 size limit.
    full.profiles.clear();
    full.stacks={{{3},0,false,false}};
    for(int i=cardCount;i<maxCards;++i){
        full.stacks[0].members.push_back(i);
        full.extras[i-cardCount].city.front()=wchar_t(L'甲'+i);
    }
    full.stacks[0].separated.assign(full.stacks[0].members.size(),full.slot(3));
    for(int i=0;i<maxProfiles;++i)
        full.profiles.push_back(full.capture(std::wstring(maxProfileName,wchar_t(L'甲'+i))));
    REQUIRE(saveState(dir,full)&&versionByte()==12&&loadState(dir,parsed)); // 27th slot needs v12.
    REQUIRE(parsed.capture(L"")==full.capture(L"")&&parsed.profiles==full.profiles);
    mixed.stacks.clear();
    mixed.profiles.clear();
    REQUIRE(saveState(dir,mixed)&&versionByte()==7&&loadState(dir,parsed));
    REQUIRE(parsed.stacks.empty()&&parsed.extras==mixed.extras&&parsed.profiles.empty());
    // A reader that doesn't share delete can briefly prevent an atomic
    // page switch from replacing widgets.dat. Never lose the new selection.
    {
        HANDLE reader=CreateFileW(live.c_str(),GENERIC_READ,FILE_SHARE_READ,
                                  nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        REQUIRE(reader!=INVALID_HANDLE_VALUE);
        std::jthread release([reader]{Sleep(12);CloseHandle(reader);});
        mixed.tasks={{L"保存翻页",false}};
        REQUIRE(saveState(dir,mixed)&&loadState(dir,parsed));
        REQUIRE(parsed.tasks.size()==1&&parsed.tasks.front().text==L"保存翻页");
    }
    REQUIRE(fs::remove(live) && fs::remove(backup) && fs::remove(dir));
    return 0;
}

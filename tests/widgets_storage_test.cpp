#include "Storage.h"
#include "TaskTint.h"
#include <fstream>
#include <iostream>
#include <limits>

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
    legacy.city = L"过期城市";
    legacy.longitude = -71;
    legacy.slots[3].placed = true;
    legacy.musicOnline = true;
    legacy.taskTint = 3;
    legacy.doubleWidth[int(Kind::Calendar)] = true;
    legacy.dates = {{2026,12,15,L"旧值"}};
    legacy.slots[4].visible = false;
    REQUIRE(loadState(dir, legacy));
    REQUIRE(legacy.taskTint == 0);
    REQUIRE(legacy.doubleWidth == defaultWidths && legacy.dates.empty());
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
    REQUIRE(fs::remove(live) && fs::remove(backup) && fs::remove(dir));
    return 0;
}

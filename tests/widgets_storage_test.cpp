#include "Storage.h"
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
    REQUIRE(loadState(dir, legacy));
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
    REQUIRE(loadState(dir, upgraded));
    REQUIRE(upgraded.city == L"New York" && upgraded.latitude == legacy.latitude &&
            upgraded.longitude == legacy.longitude && upgraded.tasks[0].text == L"阅读");
    REQUIRE(!upgraded.slots[3].visible && upgraded.slots[3].placed &&
            upgraded.slots[3].monitor == L"天气屏" && upgraded.slots[3].x == .3);
    fs::resize_file(live, 8);
    REQUIRE(loadState(dir, upgraded) && upgraded.city.empty() && upgraded.tasks.size() == 2);
    REQUIRE(upgraded.zoom == 85 && upgraded.slots[2].monitor == L"A");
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
    test.slots[0] = {false, true, L"\\\\.\\DISPLAY2", .75, .1};
    test.digital = test.locked = true;
    // The existing byte field stores the exact requested percentage. All
    // prior presets and every intermediate value must survive a restart.
    for (int percent = 75; percent <= 130; ++percent) {
        test.zoom = percent;
        State saved;
        REQUIRE(saveState(dir, test) && loadState(dir, saved));
        REQUIRE(saved.zoom == percent && saved.locked && saved.digital && saved.inkMode == 2);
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
    REQUIRE(parsed.city == test.city && parsed.latitude == test.latitude && parsed.longitude == test.longitude);
    REQUIRE(saveState(dir, State{}));
    fs::resize_file(live, 4);
    REQUIRE(loadState(dir, parsed) && parsed.tasks.size() == 2 && parsed.zoom == 115);
    fs::resize_file(backup, 0);
    REQUIRE(!loadState(dir, parsed) && parsed.tasks.size() == 2);
    REQUIRE(fs::remove(live) && fs::remove(backup) && fs::remove(dir));
    return 0;
}

#include "DockShell.h"
#include "Presentation.h"
#include <shlobj.h>
#include <wrl/client.h>
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>

namespace {
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;
using namespace dock;

#define CHECK(x) do { if (!(x)) { std::cerr << "failed line " << __LINE__ << ": " #x "\n"; return 1; } } while (0)

struct Scratch {
    fs::path root;
    ~Scratch() {
        std::error_code ignored;
        for (auto file : {L"settings.dat", L"settings.bak", L"settings.dat.tmp", L"settings.bak.tmp",
                          L"应用.lnk", L"document.lnk", L"missing.lnk", L"store.lnk"})
            fs::remove(root / file, ignored);
        fs::remove(root, ignored);
    }
};

bool shortcut(fs::path path, fs::path target, PCIDLIST_ABSOLUTE id = nullptr) {
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> file;
    return SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) &&
           SUCCEEDED(id ? link->SetIDList(id) : link->SetPath(target.c_str())) &&
           SUCCEEDED(link->SetArguments(L"\"two words\"")) &&
           SUCCEEDED(link.As(&file)) && SUCCEEDED(file->Save(path.c_str(), TRUE));
}

bool verifyIcon(const std::wstring& path, int pixels) {
    auto h = icon(path, pixels);
    if (!h) return false;
    ICONINFO info{};
    BITMAP bitmap{};
    bool good = GetIconInfo(h, &info) && GetObjectW(info.hbmColor, sizeof(bitmap), &bitmap) &&
                bitmap.bmWidth >= 16 && bitmap.bmHeight >= 16;
    if (good) {
        auto dc = CreateCompatibleDC(nullptr);
        BITMAPINFO bi{};
        bi.bmiHeader = {sizeof(BITMAPINFOHEADER), bitmap.bmWidth, -bitmap.bmHeight, 1, 32, BI_RGB};
        std::vector<DWORD> bits(bitmap.bmWidth * bitmap.bmHeight);
        GetDIBits(dc, info.hbmColor, 0, bitmap.bmHeight, bits.data(), &bi, DIB_RGB_COLORS);
        DeleteDC(dc);
        size_t opaque = 0;
        for (auto pixel : bits) if ((pixel >> 24) > 96) ++opaque;
        std::cout << "Icon " << bitmap.bmWidth << "x" << bitmap.bmHeight
                  << ", opaque pixels " << opaque << "/" << bits.size() << '\n';
        good = opaque > 0;
    }
    if (info.hbmColor) DeleteObject(info.hbmColor);
    if (info.hbmMask) DeleteObject(info.hbmMask);
    DestroyIcon(h);
    return good;
}

// Exercise the same OLE callbacks used by Explorer without moving the user's
// pointer, opening windows, or using the clipboard.
int verifyDrop(const std::wstring& path) {
    PIDLIST_ABSOLUTE id = nullptr;
    CHECK(SUCCEEDED(SHParseDisplayName(path.c_str(), nullptr, &id, 0, nullptr)));
    ComPtr<IShellItemArray> items;
    PCIDLIST_ABSOLUTE entry = id;
    CHECK(SUCCEEDED(SHCreateShellItemArrayFromIDLists(1, &entry, &items)));
    CoTaskMemFree(id);
    ComPtr<IDataObject> object;
    CHECK(SUCCEEDED(items->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&object))));
    ComPtr<IDropTarget> target;
    bool active = false;
    POINT dropped{};
    std::vector<std::wstring> paths;
    target.Attach(makeDropTarget([&](auto list, POINT pt) { paths = std::move(list); dropped = pt; },
                                 [&](POINT, bool preview) { active = preview; }));
    const POINTL pos{-245, 970};
    DWORD effect = DROPEFFECT_MOVE;
    CHECK(SUCCEEDED(target->DragEnter(object.Get(), 0, pos, &effect)) && !active && !effect);
    CHECK(SUCCEEDED(target->DragLeave()) && !active && paths.empty());
    effect = DROPEFFECT_MOVE | DROPEFFECT_COPY | DROPEFFECT_LINK;
    CHECK(SUCCEEDED(target->DragEnter(object.Get(), 0, pos, &effect)) && active && effect == DROPEFFECT_LINK);
    CHECK(SUCCEEDED(target->DragLeave()) && !active && paths.empty());
    effect = DROPEFFECT_COPY;
    CHECK(SUCCEEDED(target->DragEnter(object.Get(), 0, pos, &effect)) && active && effect == DROPEFFECT_COPY);
    CHECK(SUCCEEDED(target->Drop(object.Get(), 0, pos, &effect)) && !active && effect == DROPEFFECT_COPY);
    CHECK(dropped.x == pos.x && dropped.y == pos.y && paths.size() == 1);
    CHECK(!_wcsicmp(paths.front().c_str(), path.c_str()));
    return 0;
}

int run() {
    wchar_t directory[MAX_PATH]{};
    CHECK(GetSystemDirectoryW(directory, MAX_PATH));
    auto exe = fs::path(directory) / L"notepad.exe";
    CHECK(valid(exe));
    CHECK(!valid(directory));
    CHECK(!valid(L"notepad.exe"));
    CHECK(!valid(L"shell:AppsFolder\\..\\other"));
    CHECK(!valid(L"shell:AppsFolder\\nonexistent_LumaTiles_test!App"));
    CHECK(!valid(L"https://example.invalid/unsafe.exe"));
    CHECK(!valid(L"C:\\nonexistent_LumaTiles_test.exe"));
    CHECK(verifyIcon(exe, 96));

    auto dir = fs::temp_directory_path() /
               (L"LumaTiles-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    CHECK(fs::create_directory(dir));
    Scratch scratch{dir};
    auto pin = dir / L"应用.lnk";
    CHECK(shortcut(pin, exe));
    CHECK(valid(pin) && label(pin) == L"应用");
    CHECK(verifyIcon(pin, 72));
    CHECK(verifyDrop(pin) == 0);
    auto missing = dir / L"missing.lnk";
    CHECK(shortcut(missing, dir / L"missing.exe") && !valid(missing));

    Config a{{exe.wstring(), pin.wstring()}, 2, 1, L"\\\\.\\DISPLAY2", .173, 1};
    Config b = a, out;
    std::swap(b.paths[0], b.paths[1]);
    b.x = .5;
    CHECK(!load(dir, out) && out.material == 2 && out.glassPercent() == 100);
    CHECK(save(dir, a));
    fs::resize_file(dir / L"settings.dat", 0);
    CHECK(load(dir, out) && out.paths == a.paths);
    CHECK(save(dir, a) && save(dir, b));
    CHECK(load(dir, out) && out.paths == b.paths && out.size == 2 && out.material == 1 &&
          out.monitor == b.monitor && out.x == b.x && out.y == b.y);
    auto doc = dir / L"document.lnk";
    CHECK(shortcut(doc, dir / L"settings.dat") && !valid(doc));
    auto invalid = b;
    invalid.y = std::numeric_limits<double>::quiet_NaN();
    CHECK(!save(dir, invalid));
    invalid = b;
    invalid.paths.resize(65, exe.wstring());
    CHECK(!save(dir, invalid));
    CHECK(load(dir, out) && out.paths == b.paths);

    std::fstream damaged(dir / L"settings.dat", std::ios::in | std::ios::out | std::ios::binary);
    damaged.seekp(10);
    damaged.put('!');
    damaged.close();
    CHECK(load(dir, out) && out.paths == a.paths && out.x == a.x);
    CHECK(save(dir, b));
    fs::resize_file(dir / L"settings.dat", 5);
    CHECK(load(dir, out) && out.paths == a.paths);
    fs::resize_file(dir / L"settings.bak", 0);
    CHECK(!load(dir, out) && out.paths == a.paths);
    CHECK(save(dir, {}) && load(dir, out) && out.paths.empty() && out.glassPercent() == 100);
    std::cout << "EXE, shortcut, invalid targets, persistence, ordering and recovery passed\n";

    // A default 0.2.4 settings.dat, including the original FNV-1a checksum.
    constexpr std::array<DWORD, 10> legacy{
        0x0144444c, 1, 0, 0, 0x3fe00000, 0, 0x3ff00000, 0, 0, 0xdc9b191f};
    auto matches = [&]<size_t N>(const std::array<DWORD, N>& expected) {
        std::array<DWORD, N> bytes{};
        std::ifstream input(dir / L"settings.dat", std::ios::binary);
        return input.read(reinterpret_cast<char*>(bytes.data()), sizeof bytes) &&
               input.peek() == EOF && bytes == expected;
    };
    Config balanced;
    balanced.material = 0;
    CHECK(save(dir, balanced) && matches(legacy) && load(dir, out) && out.glassPercent() == 50);
    for (int mode : {1, 2}) {
        b.wallpaperMode = mode;
        CHECK(save(dir, b) && load(dir, out) && out.wallpaperMode == mode && out.paths == b.paths);
    }
    for (int mode : {-1, 3}) {
        b.wallpaperMode = mode;
        CHECK(!save(dir, b));
    }
    CHECK(load(dir, out) && out.wallpaperMode == 2);
    // An invalid mode with a correct checksum must still trigger recovery from v2.
    constexpr DWORD invalidMode[]{0x0244444c, 1, 0, 0, 0x3fe00000, 0, 0x3ff00000, 0, 0, 3, 0xcbfb9579};
    {
        std::ofstream file(dir / L"settings.dat", std::ios::binary);
        CHECK(file.write(reinterpret_cast<const char*>(invalidMode), sizeof invalidMode));
    }
    CHECK(load(dir, out) && out.wallpaperMode == 1 && out.paths == b.paths);
    CHECK(save(dir, balanced) && matches(legacy) && load(dir, out) && out.wallpaperMode == 0);
    std::cout << "Wallpaper modes, legacy compatibility and invalid mode recovery passed\n";

    // Each new setting alone requires v3. All old fields must survive the upgrade.
    auto roundTrip = [&](const Config& c) {
        return save(dir, c) && load(dir, out) && out.paths == c.paths && out.size == c.size &&
            out.material == c.material && out.glassPercent() == c.glassPercent() &&
            out.monitor == c.monitor && out.x == c.x && out.y == c.y &&
            out.wallpaperMode == c.wallpaperMode && out.hidden == c.hidden &&
            out.iconScale == c.iconScale && out.theme == c.theme && out.accent == c.accent;
    };
    auto hidden = a;
    hidden.hidden = true;
    CHECK(roundTrip(hidden) && roundTrip(a));
    for (int mode : {1, 2}) {
        auto c = a;
        c.theme = mode;
        CHECK(roundTrip(c));
    }
    for (int accent = 1; accent <= 7; ++accent) {
        auto c = a;
        c.accent = accent;
        CHECK(roundTrip(c));
    }
    for (int percent : {70, 82, 99, 100, 120, 140}) {
        auto c = a;
        c.iconScale = percent;
        CHECK(roundTrip(c));
    }
    auto custom = a;
    custom.wallpaperMode = 1;
    custom.hidden = true;
    custom.iconScale = 87;
    custom.theme = 2;
    custom.accent = 6;
    CHECK(roundTrip(custom));
    for (int value : {-1, 3}) {
        auto c = custom;
        c.theme = value;
        CHECK(!save(dir, c));
    }
    for (int value : {-1, 8}) {
        auto c = custom;
        c.accent = value;
        CHECK(!save(dir, c));
    }
    for (int value : {-1, 1, 69, 141}) {
        auto c = custom;
        c.iconScale = value;
        CHECK(!save(dir, c));
    }
    CHECK(load(dir, out) && out.iconScale == 87 && out.theme == 2 && out.accent == 6);

    // Verify fixed binary layouts independently of the production decoder.
    constexpr std::array<DWORD, 11> v2{
        0x0244444c, 1, 0, 0, 0x3fe00000, 0, 0x3ff00000, 0, 0, 2, 0x7bcf5668};
    constexpr std::array<DWORD, 15> v3{
        0x0344444c, 1, 0, 0, 0x3fe00000, 0, 0x3ff00000, 0, 0, 0, 1, 117, 1, 7, 0xfe073a7b};
    Config fixture = balanced;
    fixture.wallpaperMode = 2;
    CHECK(roundTrip(fixture) && matches(v2));
    CHECK(roundTrip(custom));
    fixture.wallpaperMode = 0;
    fixture.hidden = true;
    fixture.iconScale = 117;
    fixture.theme = 1;
    fixture.accent = 7;
    CHECK(roundTrip(fixture) && matches(v3));
    // Bad fields with valid checksums, and an unknown future version, all
    // recover the preceding v3 revision including its application order.
    constexpr std::array<DWORD, 15> malformed[] = {
        {0x0344444c, 1, 0, 0, 0x3fe00000, 0, 0x3ff00000, 0, 0, 0, 2, 117, 1, 7, 0x79101258},
        {0x0344444c, 1, 0, 0, 0x3fe00000, 0, 0x3ff00000, 0, 0, 0, 0xffffffff, 117, 1, 7, 0xaef33af6},
        {0x0344444c, 1, 0, 0, 0x3fe00000, 0, 0x3ff00000, 0, 0, 0, 1,  69, 1, 7, 0x53b2314b},
        {0x0344444c, 1, 0, 0, 0x3fe00000, 0, 0x3ff00000, 0, 0, 0, 1, 141, 1, 7, 0x60a2d483},
        {0x0344444c, 1, 0, 0, 0x3fe00000, 0, 0x3ff00000, 0, 0, 0, 1, 117, 3, 7, 0x7818fc79},
        {0x0344444c, 1, 0, 0, 0x3fe00000, 0, 0x3ff00000, 0, 0, 0, 1, 117, 1, 8, 0xccd18104},
        {0x0444444c, 1, 0, 0, 0x3fe00000, 0, 0x3ff00000, 0, 0, 0, 1, 117, 1, 7, 0x8cf0aa8e},
        {0x0544444c, 1, 0, 0, 0x3fe00000, 0, 0x3ff00000, 0, 0, 0, 1, 117, 1, 7, 0x5cf10269}
    };
    for (const auto& bytes : malformed) {
        std::ofstream file(dir / L"settings.dat", std::ios::binary);
        CHECK(file.write(reinterpret_cast<const char*>(bytes.data()), sizeof bytes));
        file.close();
        CHECK(load(dir, out) && out.paths == custom.paths && out.wallpaperMode == 1 &&
              out.hidden && out.iconScale == 87 && out.theme == 2 && out.accent == 6);
    }
    CHECK(roundTrip(balanced) && matches(legacy));
    std::cout << "v1/v2/v3 compatibility, hidden flag, icon percentage, theme, accent and recovery passed\n";

    // Preserve all three original presets, including the separate laboratory
    // default. Intermediate values must reach the actual shader constants.
    luma::Settings style;
    CHECK(style.preset == 0 && style.glassPercent() == 50);
    for (int preset : {0, 1, 2}) {
        auto c = custom;
        c.material = preset;
        const int expected = preset == 0 ? 50 : preset == 1 ? 0 : 100;
        style.applyPreset(preset);
        CHECK(roundTrip(c) && out.glassPercent() == expected && style.preset == preset &&
              style.glassPercent() == expected && style.mat.adaptive == (preset == 1 ? 0.f : 1.f) &&
              style.mat.roughness == (preset == 1 ? .012f : preset == 2 ? .065f : .018f) &&
              style.mat.sag == (preset == 2 ? .16f : .145f) &&
              style.mat.thickness == (preset == 2 ? .55f : .43f));
    }
    luma::Pose pose;
    luma::Frame prev{};
    auto c = custom;
    for (int percent = 0; percent <= 100; ++percent) {
        c.setGlassPercent(percent);
        CHECK(roundTrip(c) && out.glassPercent() == percent);
        style.applyGlassPercent(out.glassPercent());
        CHECK(style.glassPercent() == percent && style.preset == c.material);
        auto f = pose.snapshot(style, 512, 96, {0, 0, 512, 96}, true, false);
        CHECK(f.roughness > prev.roughness && f.sag >= prev.sag && f.thickness >= prev.thickness);
        CHECK(f.adaptive == std::min(1.f, percent / 50.f));
        if (percent > 0) {
            CHECK(f.roughness - prev.roughness < .001f && f.sag - prev.sag < .00031f &&
                  f.thickness - prev.thickness < .00241f);
        }
        prev = f;
    }
    c.setGlassPercent(-1);
    CHECK(c.glassPercent() == 0 && c.material == 1);
    c.setGlassPercent(101);
    CHECK(c.glassPercent() == 100 && c.material == 2);
    constexpr std::array<DWORD, 16> v4{
        0x0444444c, 1, 0, 0, 0x3fe00000, 0, 0x3ff00000, 0, 0, 0, 1, 117, 1, 7, 37, 0x5b5f6a5b};
    fixture.setGlassPercent(37);
    CHECK(roundTrip(fixture) && matches(v4));
    CHECK(roundTrip(custom));
    constexpr std::array<DWORD, 16> invalidGlass{
        0x0444444c, 1, 0, 0, 0x3fe00000, 0, 0x3ff00000, 0, 0, 0, 1, 117, 1, 7, 101, 0x666f2e9b};
    {
        std::ofstream file(dir / L"settings.dat", std::ios::binary);
        CHECK(file.write(reinterpret_cast<const char*>(invalidGlass.data()), sizeof invalidGlass));
    }
    CHECK(load(dir, out) && out.glassPercent() == 37 && out.accent == 7);
    fixture.setGlassPercent(50);
    CHECK(roundTrip(fixture) && matches(v3));
    std::cout << "Glass preset migration, all 101 positions, continuous response and v4 recovery passed\n";

    const std::wstring store = L"shell:AppsFolder\\Microsoft.WindowsCalculator_8wekyb3d8bbwe!App";
    PIDLIST_ABSOLUTE id = nullptr;
    if (SUCCEEDED(SHParseDisplayName(store.c_str(), nullptr, &id, 0, nullptr))) {
        CHECK(valid(store));
        CHECK(!label(store).empty() && verifyIcon(store, 96));
        CHECK(verifyDrop(store) == 0);
        auto storePin = dir / L"store.lnk";
        CHECK(shortcut(storePin, {}, id));
        CoTaskMemFree(id);
        CHECK(valid(storePin));
        CHECK(save(dir, {{store}}) && load(dir, out) && out.paths.at(0) == store);
        std::cout << "Packaged application, virtual Shell shortcut and OLE drops passed\n";
    } else {
        std::cout << "Packaged application skipped (Windows Calculator unavailable)\n";
    }
    return 0;
}
} // namespace

int wmain() {
    if (FAILED(OleInitialize(nullptr))) return 2;
    int status = run();
    OleUninitialize();
    return status;
}

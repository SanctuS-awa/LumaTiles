#include "Corrections.h"
#include <windows.h>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace luma;
namespace fs = std::filesystem;
static void expect(bool ok) { if (!ok) throw std::runtime_error("corrections test failed"); }

int main() {
    auto folder = fs::temp_directory_path() /
        (L"LumaMusic-corrections-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    expect(fs::create_directory(folder));
    auto data = folder / "corrections.dat";
    Track t;
    t.connected = true;
    t.title = L"晴天小径";
    t.artist = L"演唱者";
    t.album = L"试播";
    Corrections store;
    store.open(folder);
    expect(store.get(t).offset == 0 && store.set(t, {}));
    t.demo = true;
    expect(!store.set(t, {600, {}}) && !fs::exists(data));
    t.demo = false;
    auto lyric = folder / L"静谧 夜空.YRC";
    expect(store.set(t, {-400, lyric}));
    store.open(folder);
    expect(store.get(t).offset == -400 && store.get(t).file == lyric);
    {
        std::ifstream in(data, std::ios::binary);
        std::string raw(std::istreambuf_iterator<char>(in), {});
        for (auto& word : {t.title,t.artist,t.album})
            expect(raw.find(std::string(reinterpret_cast<const char*>(word.data()), word.size()*2)) == raw.npos);
    }
    auto other = t;
    other.album = L"现场版";
    expect(store.get(other).file.empty());
    expect(store.set(other, {200000,{}}));
    expect(store.get(other).offset == 120000 && store.get(t).offset == -400);
    HANDLE lock = CreateFileW(data.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr);
    expect(lock != INVALID_HANDLE_VALUE);
    expect(!store.set(t, {}));
    CloseHandle(lock);
    expect(store.get(t).offset == -400);
    store.open(folder);
    expect(store.get(t).file == lyric);
    expect(store.set(t, {}));
    store.open(folder);
    expect(store.get(t).file.empty() && store.get(t).offset == 0);
    for (int i = 0; i < 64; ++i) {
        t.title = std::to_wstring(i);
        expect(store.set(t, {200,{}}));
    }
    store.open(folder);
    expect(store.get(other).offset == 0 && store.get(t).offset == 200);
    std::ofstream(data, std::ios::binary | std::ios::app).put('!');
    store.open(folder);
    expect(store.get(t).offset == 0);
    expect(fs::remove(data) && fs::is_empty(folder) && fs::remove(folder));
    std::cout << "Corrections passed\n";
}

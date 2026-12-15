#include "WallpaperWatch.h"
#include <filesystem>
#include <fstream>
#include <cstdio>

namespace dock {
namespace fs=std::filesystem;
namespace {
fs::path config;
int resolutions{};
std::wstring resolve(DWORD) {
    ++resolutions;
    return config.wstring();
}

struct Scratch {
    fs::path root;
    ~Scratch(){
        std::error_code ignored;
        fs::remove(root/L"config.json",ignored);
        fs::remove(root/L"TranscodedWallpaper",ignored);
        fs::remove(root,ignored);
    }
};

bool touch(const fs::path& path){
    HANDLE file=CreateFileW(path.c_str(),FILE_WRITE_ATTRIBUTES|FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;
    FILETIME time{};
    BOOL ok=GetFileTime(file,nullptr,nullptr,&time);
    if(ok){
        ULARGE_INTEGER value{};
        value.LowPart=time.dwLowDateTime;
        value.HighPart=time.dwHighDateTime;
        value.QuadPart+=100'000'000;
        time={value.LowPart,value.HighPart};
        ok=SetFileTime(file,nullptr,nullptr,&time);
    }
    CloseHandle(file);
    return ok!=FALSE;
}
}

#define CHECK(value) do {if(!(value)){std::printf("failed line %d: %s\n",__LINE__,#value);return 1;}} while(0)
struct WallpaperWatchTest {
    static int run(){
        // No live desktop or profile data. Fake display identities exercise the
        // same source comparison code as poll(), with private files only.
        const auto root=fs::current_path()/(L"watch-test-"+std::to_wstring(GetCurrentProcessId()));
        CHECK(fs::create_directory(root));
        Scratch scratch{root};
        config=root/L"config.json";
        const auto system=root/L"TranscodedWallpaper";
        CHECK((std::ofstream(config)<<"{}").good());
        WallpaperWatch watch;
        watch.systemCopy=system.wstring();
        const auto primary=HMONITOR(INT_PTR(1)),secondary=HMONITOR(INT_PTR(2));
        WallpaperWatch::Layers layers{{primary,{HWND(INT_PTR(10)),100,{}}}};
        auto poll=[&]{return watch.update(layers,resolve);};
        CHECK(!poll()&&!poll()&&resolutions==1);
        CHECK(touch(config));
        CHECK(poll()&&!poll()&&resolutions==1);
        CHECK((std::ofstream(config,std::ios::app)<<" ").good());
        CHECK(poll()&&!poll()&&resolutions==1);
        CHECK((std::ofstream(system)<<"image").good());
        CHECK(poll()&&!poll()&&resolutions==1);
        layers[secondary]={HWND(INT_PTR(20)),200,{}};
        CHECK(poll()&&!poll()&&resolutions==2);
        layers[secondary].pid=201;
        CHECK(poll()&&!poll()&&resolutions==3);
        layers[secondary].window=HWND(INT_PTR(21));
        CHECK(poll()&&!poll()&&resolutions==4);
        CHECK(fs::remove(config));
        CHECK(poll()&&!poll()&&resolutions==4);
        layers.clear();
        CHECK(poll()&&!poll()&&resolutions==4);
        CHECK(touch(system));
        CHECK(poll()&&!poll()&&resolutions==4);
        std::puts("PASS wallpaper metadata, stable HWND, cached process paths, multiple monitors");
        return 0;
    }
};
}
int main(){return dock::WallpaperWatchTest::run();}

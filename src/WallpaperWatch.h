#pragma once
#include <windows.h>
#include <map>
#include <string>

namespace dock {
// A metadata-only hint for the existing wallpaper cache. The caller coalesces
// changes and decides when it is safe to load a new static texture.
class WallpaperWatch {
    struct Layer {
        HWND window{};
        DWORD pid{};
        std::wstring config;
        bool operator==(const Layer&) const = default;
    };
    using Layers = std::map<HMONITOR,Layer>;
    struct Stamp {
        ULONGLONG written{},size{};
        bool operator==(const Stamp&) const = default;
    };
    using Files = std::map<std::wstring,Stamp>;
    Layers layers;
    Files files;
    std::wstring systemCopy;
    bool initialized=false;
    static void inspect(Files&,const std::wstring&);
    bool update(Layers next,std::wstring (*configFor)(DWORD));
    friend struct WallpaperWatchTest;

public:
    // The first successful call establishes a baseline and returns false.
    bool poll() noexcept;
    HWND layer(HMONITOR monitor) const {
        const auto found=layers.find(monitor);
        return found==layers.end()?nullptr:found->second.window;
    }
    bool hasLayer() const {return !layers.empty();}
    bool engineTracked() const {
        for(const auto& item:layers)
            if(files.contains(item.second.config))return true;
        return false;
    }
};
}

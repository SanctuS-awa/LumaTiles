#include "WallpaperWatch.h"
#include "Backdrop.h"
#include <string_view>
#include <utility>

namespace dock {
namespace {
std::wstring windowsWallpaper(){
    std::wstring path(32768,0);
    const DWORD n=GetEnvironmentVariableW(L"APPDATA",path.data(),DWORD(path.size()));
    if(!n || n>=path.size())return {};
    path.resize(n);
    if(path.back()!=L'\\')path+=L'\\';
    return path+L"Microsoft\\Windows\\Themes\\TranscodedWallpaper";
}

std::wstring engineConfig(DWORD pid){
    std::wstring path(32768,0);
    HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if(!process)return {};
    DWORD length=DWORD(path.size());
    const BOOL ok=QueryFullProcessImageNameW(process,0,path.data(),&length);
    CloseHandle(process);
    if(!ok)return {};
    path.resize(length);
    const auto slash=path.rfind(L'\\');
    if(slash==path.npos)return {};
    const auto name=path.c_str()+slash+1;
    if(_wcsicmp(name,L"wallpaper64.exe") && _wcsicmp(name,L"wallpaper32.exe") &&
       _wcsicmp(name,L"wallpaper.exe"))return {};
    path.resize(slash+1);
    return path+L"config.json";
}

bool localMetadata(const std::wstring& path,WIN32_FILE_ATTRIBUTE_DATA& data){
    // Reject UNC and mapped drives before making filesystem queries. Do not
    // follow links or junctions that could redirect a local path to a share.
    if(path.size()<4 || path[1]!=L':' || path[2]!=L'\\' ||
       path.find_first_of(L":/",2)!=path.npos)return false;
    const wchar_t root[]{path.front(),L':',L'\\',0};
    if(GetDriveTypeW(root)!=DRIVE_FIXED)return false;
    for(size_t pos=3;;){
        const auto end=path.find(L'\\',pos);
        auto part=std::wstring_view(path).substr(pos,end-pos);
        if(part.empty()||part==L"."||part==L"..")return false;
        if(!GetFileAttributesExW(path.substr(0,end).c_str(),GetFileExInfoStandard,&data) ||
           (data.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_OFFLINE)))return false;
        if(end==path.npos)return !(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY);
        if(!(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))return false;
        pos=end+1;
    }
}
}

void WallpaperWatch::inspect(Files& next,const std::wstring& path){
    if(path.empty()||next.contains(path))return;
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if(!localMetadata(path,data))return;
    next.emplace(path,Stamp{
        (ULONGLONG(data.ftLastWriteTime.dwHighDateTime)<<32)|data.ftLastWriteTime.dwLowDateTime,
        (ULONGLONG(data.nFileSizeHigh)<<32)|data.nFileSizeLow});
}

bool WallpaperWatch::update(Layers next,std::wstring (*configFor)(DWORD)){
    Files latest;
    inspect(latest,systemCopy);
    for(auto& [monitor,layer]:next){
        const auto old=layers.find(monitor);
        if(old!=layers.end() && old->second.window==layer.window && old->second.pid==layer.pid)
            layer.config=old->second.config;
        else layer.config=configFor(layer.pid);
        inspect(latest,layer.config);
    }
    const bool changed=initialized && (layers!=next || files!=latest);
    layers=std::move(next);
    files=std::move(latest);
    initialized=true;
    return changed;
}

bool WallpaperWatch::poll() noexcept {
    try{
        Layers next;
        auto collect=[](HMONITOR m,HDC,LPRECT,LPARAM arg) noexcept -> BOOL {
            if(HWND art=luma::Backdrop::wallpaperWindow(m)){
                DWORD pid{};
                if(!GetWindowThreadProcessId(art,&pid))return FALSE;
                try{reinterpret_cast<Layers*>(arg)->emplace(m,Layer{art,pid,{}});}
                catch(...){return FALSE;}
            }
            return TRUE;
        };
        if(!EnumDisplayMonitors(nullptr,nullptr,collect,LPARAM(&next)))return false;
        if(!initialized)systemCopy=windowsWallpaper();
        return update(std::move(next),engineConfig);
    }catch(...){
        // Monitoring is optional. Keep the last known sources on enumeration failures.
        return false;
    }
}
}

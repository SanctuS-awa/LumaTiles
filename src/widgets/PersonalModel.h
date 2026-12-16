#pragma once
#include <windows.h>
#include <array>
#include <filesystem>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

struct IDataObject;
namespace widgets {
namespace personal {
constexpr int noteLimit=2048, pathLimit=32767, shelfLimit=32, rows=3;
constexpr wchar_t albumFile[]=L"photo-folder.txt", noteFile[]=L"note.txt";
namespace fs=std::filesystem;

// Content is shared by every layout, unlike position and visibility.
bool readText(const fs::path& file,int limit,std::wstring& text);
bool storeText(const fs::path& file,int limit,const std::wstring& text);
bool localPath(const std::wstring& path);
bool available(const std::wstring& path);
struct Shelf {
    std::vector<std::wstring> files;
    int add(const std::vector<std::wstring>& paths);
    void remove(int index);
};
// A newly allocated object owns a CF_HDROP copy of the path, never the file.
HRESULT copyObject(const std::wstring& path,IDataObject** result);

struct Texture;
struct Photo {
    std::wstring file;
    UINT width{},height{};
    std::vector<BYTE> pixels;
    std::shared_ptr<Texture> texture;
};
struct Album {
    std::shared_ptr<Photo> image;
    bool multiple=false;
};
Album nextPhoto(const std::wstring& directory,const std::wstring& current,int step,
                std::stop_token cancel={});
}

struct PersonalView {
    std::array<std::wstring,personal::rows> names;
    int start=0,total=0,stale=-1;
    bool drop=false;
    std::shared_ptr<personal::Photo> photo,previous;
    ULONGLONG fadeStart=0;
    float fade=1;
    std::wstring status;
    struct Line {int start=0,length=0;};
    std::vector<Line> lines;
    float lineHeight=20;
};
} // widgets

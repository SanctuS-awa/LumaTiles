#include "DockShell.h"

#include <shellapi.h>
#include <shlobj.h>
#include <winver.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>

namespace dock {
namespace {
using Microsoft::WRL::ComPtr;
using std::wstring;
using Paths = std::vector<wstring>;
namespace fs = std::filesystem;

constexpr size_t maxItems = 64, maxText = 32767;
constexpr std::wstring_view appPrefix = L"shell:AppsFolder\\";
constexpr wchar_t mainName[] = L"settings.dat", backupName[] = L"settings.bak";

bool app(const wstring& s) {
    return s.starts_with(appPrefix) && s.size() > appPrefix.size() &&
           s.find_first_of(L"\\/:", appPrefix.size()) == s.npos;
}

bool extension(const wstring& path, const wchar_t* ext) {
    const auto part = path.find_last_of(L'.');
    return part != path.npos && !_wcsicmp(path.c_str() + part, ext);
}

bool supported(const wstring& path) {
    if (path.empty() || path.size() > maxText || path.find(L'\0') != path.npos) return false;
    return app(path) || (fs::path(path).is_absolute() &&
                        (extension(path, L".exe") || extension(path, L".lnk")));
}

// Small versioned binary payload. Length-prefixed UTF-16 preserves shell names
// and directions exactly. The checksum covers all fields before the footer.
using Bytes = std::vector<BYTE>;
constexpr DWORD version1 = 0x0144444c; // LDD + format version 1
constexpr DWORD version2 = 0x0244444c; // Adds wallpaper mode before the checksum.
constexpr DWORD version3 = 0x0344444c; // Adds hidden flag, icon scale, theme and accent.
constexpr DWORD version4 = 0x0444444c; // Adds a custom glass percentage after the v3 fields.
constexpr DWORD maxBytes = 5 * 1024 * 1024;
DWORD checksum(std::span<const BYTE> bytes) {
    DWORD hash = 2166136261u;
    for (BYTE b : bytes) hash = (hash ^ b) * 16777619u;
    return hash;
}

bool sane(const Config& cfg) {
    return cfg.size >= 0 && cfg.size <= 2 && cfg.material >= 0 && cfg.material <= 2 &&
        (cfg.customGlass == -1 || (cfg.customGlass > 0 && cfg.customGlass < 100 &&
            cfg.customGlass != 50 && cfg.material == luma::nearestGlassPreset(cfg.customGlass))) &&
        cfg.wallpaperMode >= 0 && cfg.wallpaperMode <= 2 &&
        (cfg.iconScale == 0 || (cfg.iconScale >= 70 && cfg.iconScale <= 140)) &&
        cfg.theme >= 0 && cfg.theme <= 2 && cfg.accent >= 0 && cfg.accent <= 7 &&
        cfg.x >= 0 && cfg.x <= 1 && cfg.y >= 0 && cfg.y <= 1 &&
        cfg.monitor.size() <= maxText && cfg.monitor.find(L'\0') == wstring::npos &&
        cfg.paths.size() <= maxItems && std::all_of(cfg.paths.begin(), cfg.paths.end(), supported);
}

Bytes encode(const Config& cfg) {
    Bytes bytes;
    auto put = [&](auto value) {
        const BYTE* first = reinterpret_cast<const BYTE*>(&value);
        bytes.insert(bytes.end(), first, first + sizeof(value));
    };
    auto putText = [&](const wstring& s) {
        put(DWORD(s.size()));
        const BYTE* first = reinterpret_cast<const BYTE*>(s.data());
        bytes.insert(bytes.end(), first, first + s.size() * sizeof(wchar_t));
    };
    // Preserve older formats, including recovery copies, when no new fields are needed.
    const DWORD version = cfg.customGlass >= 0 ? version4 :
                          (cfg.hidden || cfg.iconScale || cfg.theme || cfg.accent) ? version3 :
                          cfg.wallpaperMode ? version2 : version1;
    put(version);
    put(cfg.size);
    put(cfg.material);
    put(cfg.x);
    put(cfg.y);
    putText(cfg.monitor);
    put(DWORD(cfg.paths.size()));
    for (auto& s : cfg.paths) putText(s);
    if (version != version1) put(cfg.wallpaperMode);
    if (version >= version3) {
        put(std::uint32_t(cfg.hidden));
        put(cfg.iconScale);
        put(cfg.theme);
        put(cfg.accent);
    }
    if (version == version4) put(cfg.customGlass);
    put(checksum(bytes));
    return bytes;
}

bool decode(std::span<const BYTE> bytes, Config& cfg) {
    auto read = [&](void* dest, size_t n) {
        if (n > bytes.size()) return false;
        memcpy(dest, bytes.data(), n);
        bytes = bytes.subspan(n);
        return true;
    };
    auto get = [&](auto& value) { return read(&value, sizeof(value)); };
    auto getText = [&](wstring& s) {
        DWORD len;
        if (!get(len) || len > maxText) return false;
        s.resize(len);
        return read(s.data(), len * sizeof(wchar_t));
    };
    if (bytes.size() < sizeof(DWORD)) return false;
    const auto expected = checksum(bytes.first(bytes.size() - sizeof(DWORD)));
    DWORD version, count, hash;
    Config parsed;
    if (!get(version) || (version != version1 && version != version2 && version != version3 && version != version4) ||
        !get(parsed.size) || !get(parsed.material) ||
        !get(parsed.x) || !get(parsed.y) || !getText(parsed.monitor) ||
        !get(count) || count > maxItems) return false;
    parsed.paths.resize(count);
    for (auto& s : parsed.paths) if (!getText(s)) return false;
    if (version != version1 && !get(parsed.wallpaperMode)) return false;
    if (version >= version3) {
        std::uint32_t hidden;
        if (!get(hidden) || hidden > 1 || !get(parsed.iconScale) ||
            !get(parsed.theme) || !get(parsed.accent)) return false;
        parsed.hidden = hidden != 0;
    }
    if (version == version4 && (!get(parsed.customGlass) || parsed.customGlass < 0)) return false;
    if (!get(hash) || !bytes.empty() || expected != hash || !sane(parsed)) return false;
    cfg = std::move(parsed);
    return true;
}

bool readFile(const fs::path& file, Config& cfg) {
    HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER n{};
    Bytes bytes;
    DWORD received = 0;
    if (GetFileSizeEx(h, &n) && n.QuadPart > 0 && n.QuadPart <= maxBytes) {
        bytes.resize(n.LowPart);
        if (!ReadFile(h, bytes.data(), n.LowPart, &received, nullptr)) received = 0;
    }
    CloseHandle(h);
    return received && received == bytes.size() && decode(bytes, cfg);
}

bool commit(const fs::path& dest, const Config& cfg) {
    const auto bytes = encode(cfg);
    auto file = dest;
    file += L".tmp";
    HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = WriteFile(h, bytes.data(), DWORD(bytes.size()), &written, nullptr) &&
              written == bytes.size() && FlushFileBuffers(h);
    CloseHandle(h);
    if (ok && MoveFileExW(file.c_str(), dest.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFileW(file.c_str());
    return false;
}

wstring takeString(PWSTR p) {
    wstring out = p ? p : L"";
    CoTaskMemFree(p);
    return out;
}

} // namespace

wstring dataFolder() {
    PWSTR p = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p))) return {};
    const fs::path root(takeString(p));
    const auto current = root / L"LumaTiles";
    const auto legacy = root / L"LumaDock";
    // Keep upgrades on the same files and single-instance identity, without
    // copying a user's to-do list, weather city, or pinned applications.
    std::error_code ec;
    if (!fs::is_directory(current, ec) && fs::is_directory(legacy, ec))
        return legacy.wstring();
    return current.wstring();
}

bool load(const wstring& folder, Config& cfg) {
    if (folder.empty()) return false;
    return readFile(fs::path(folder) / mainName, cfg) ||
           readFile(fs::path(folder) / backupName, cfg);
}

bool save(const wstring& folder, const Config& cfg) {
    if (folder.empty() || !sane(cfg)) return false;
    std::error_code error;
    const fs::path root(folder);
    fs::create_directories(root, error);
    if (error) return false;
    Config previous;
    // First save gets a recovery copy too. A damaged primary must never
    // overwrite a good backup after recovery.
    if (readFile(root / mainName, previous))
        return commit(root / backupName, previous) && commit(root / mainName, cfg);
    return commit(root / mainName, cfg) &&
           (readFile(root / backupName, previous) || commit(root / backupName, cfg));
}

namespace {
using Item = ComPtr<IShellItem>;

Item shellItem(const wstring& path) {
    Item item;
    SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item));
    return item;
}

wstring name(IShellItem* item, SIGDN type) {
    PWSTR s = nullptr;
    if (!item || FAILED(item->GetDisplayName(type, &s))) return {};
    return takeString(s);
}

Item appsFolder() {
    Item item;
    SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(&item));
    return item;
}

// The Applications folder has virtual children. Persist their parsing name,
// never a localized title or arbitrary shell: URI supplied as text.
wstring appPath(IShellItem* item) {
    Item parent;
    if (!item || FAILED(item->GetParent(&parent))) return {};
    auto folder = appsFolder();
    int order = -1;
    if (!folder || FAILED(parent->Compare(folder.Get(), SICHINT_CANONICAL, &order)) || order) return {};
    const auto path = wstring(appPrefix) + name(item, SIGDN_PARENTRELATIVEPARSING);
    return app(path) ? path : wstring{};
}

bool fileExists(const wstring& path) {
    const auto attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

bool appShortcut(const wstring& path) {
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> file;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) ||
        FAILED(link.As(&file)) || FAILED(file->Load(path.c_str(), STGM_READ))) return false;
    wstring target(maxText + 1, L'\0');
    if (SUCCEEDED(link->GetPath(target.data(), int(target.size()), nullptr, 0))) {
        target.resize(wcslen(target.c_str()));
        if (extension(target, L".exe") && fileExists(target)) return true;
    }
    PIDLIST_ABSOLUTE id = nullptr;
    if (FAILED(link->GetIDList(&id)) || !id) return false;
    Item item;
    SHCreateItemFromIDList(id, IID_PPV_ARGS(&item));
    CoTaskMemFree(id);
    return !appPath(item.Get()).empty();
}

Paths entries(IShellItemArray* items) {
    Paths result;
    DWORD n = 0;
    if (!items || FAILED(items->GetCount(&n))) return result;
    for (DWORD i = 0; i < std::min(DWORD(maxItems), n); ++i) {
        Item item;
        if (FAILED(items->GetItemAt(i, &item))) continue;
        auto path = name(item.Get(), SIGDN_FILESYSPATH);
        if (path.empty()) path = appPath(item.Get());
        if (!path.empty()) result.push_back(std::move(path));
    }
    return result;
}

Paths readDrop(IDataObject* object) {
    ComPtr<IShellItemArray> array;
    if (SUCCEEDED(SHCreateShellItemArrayFromDataObject(object, IID_PPV_ARGS(&array)))) {
        auto paths = entries(array.Get());
        if (!paths.empty()) return paths;
    }
    // Some sources expose only CF_HDROP, without a Shell ID-list array.
    Paths paths;
    FORMATETC format{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM medium{};
    if (SUCCEEDED(object->GetData(&format, &medium))) {
        auto h = reinterpret_cast<HDROP>(medium.hGlobal);
        UINT count = std::min(UINT(maxItems), DragQueryFileW(h, UINT(-1), nullptr, 0));
        for (UINT i = 0; i < count; ++i) {
            UINT length = DragQueryFileW(h, i, nullptr, 0);
            if (!length || length > maxText) continue;
            wstring s(length + 1, L'\0');
            if (DragQueryFileW(h, i, s.data(), length + 1) == length) {
                s.resize(length);
                paths.push_back(std::move(s));
            }
        }
        ReleaseStgMedium(&medium);
    }
    return paths;
}

class DropTarget final : public IDropTarget {
    ULONG refs_ = 1;
    DropCallback add_;
    PreviewCallback preview_;
    bool active_ = false;

public:
    DropTarget(DropCallback add, PreviewCallback preview)
        : add_(std::move(add)), preview_(std::move(preview)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** result) override {
        if (!result) return E_POINTER;
        *result = nullptr;
        if (iid != IID_IUnknown && iid != IID_IDropTarget) return E_NOINTERFACE;
        *result = static_cast<IDropTarget*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const auto n = --refs_;
        if (!n) delete this;
        return n;
    }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* object, DWORD key, POINTL pt, DWORD* effect) override {
        // Avoid reading or resolving shortcuts during pointer motion.
        FORMATETC format{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        active_ = SUCCEEDED(object->QueryGetData(&format));
        if (!active_) {
            format.cfFormat = CLIPFORMAT(RegisterClipboardFormatW(CFSTR_SHELLIDLIST));
            active_ = SUCCEEDED(object->QueryGetData(&format));
        }
        return DragOver(key, pt, effect);
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL pt, DWORD* effect) override {
        // Pinning never moves or deletes the item at its origin.
        *effect = active_ ? (*effect & DROPEFFECT_LINK ? DROPEFFECT_LINK : *effect & DROPEFFECT_COPY)
                          : DROPEFFECT_NONE;
        preview_({pt.x, pt.y}, *effect != DROPEFFECT_NONE);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override {
        active_ = false;
        preview_({}, false);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* object, DWORD key, POINTL pt, DWORD* effect) override {
        DragOver(key, pt, effect);
        DragLeave();
        if (*effect) {
            auto paths = readDrop(object);
            if (paths.empty()) *effect = DROPEFFECT_NONE;
            add_(std::move(paths), {pt.x, pt.y});
        }
        return S_OK;
    }
};

} // namespace

IDropTarget* makeDropTarget(DropCallback add, PreviewCallback preview) {
    return new DropTarget(std::move(add), std::move(preview));
}

bool registerDrop(HWND hwnd, DropCallback add, PreviewCallback preview) {
    auto target = makeDropTarget(std::move(add), std::move(preview));
    auto hr = RegisterDragDrop(hwnd, target);
    target->Release();
    return SUCCEEDED(hr);
}

bool valid(const wstring& path) {
    if (!supported(path)) return false;
    if (app(path)) {
        auto item = shellItem(path);
        return item && !appPath(item.Get()).empty();
    }
    if (!fileExists(path)) return false;
    return extension(path, L".exe") || appShortcut(path);
}

wstring label(const wstring& path) {
    // Resolve the executable's localized title on the icon worker. A shortcut
    // keeps its own user-assigned name, including for multiple app profiles.
    if (!app(path) && extension(path,L".exe")) {
        DWORD size = GetFileVersionInfoSizeW(path.c_str(), nullptr);
        if (size && size <= 4 * 1024 * 1024) {
            Bytes data(size);
            struct Translation { WORD lang, charset; };
            void* table{};
            UINT n{};
            if (GetFileVersionInfoW(path.c_str(), 0, size, data.data()) &&
                VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", &table, &n)) {
                for (size_t i=0; i<n/sizeof(Translation); ++i) {
                    auto entry=static_cast<Translation*>(table)[i];
                    wchar_t key[128]{};
                    swprintf_s(key,L"\\StringFileInfo\\%04x%04x\\FileDescription",entry.lang,entry.charset);
                    void* value{};
                    UINT chars{};
                    if (VerQueryValueW(data.data(),key,&value,&chars) && chars>1 && chars<=64) {
                        auto* text=static_cast<wchar_t*>(value);
                        if (!text[chars-1] && *text) return text;
                    }
                }
            }
        }
    }
    if (!app(path)) return fs::path(path).stem().wstring();
    auto title = name(shellItem(path).Get(), SIGDN_NORMALDISPLAY);
    return title.empty() ? path.substr(appPrefix.size()) : title;
}

HICON icon(const wstring& path, int pixels) {
    pixels = std::clamp(pixels, 16, 256);
    auto item = shellItem(path);
    ComPtr<IShellItemImageFactory> images;
    HBITMAP color = nullptr;
    if (item && SUCCEEDED(item.As(&images)) &&
        SUCCEEDED(images->GetImage({pixels, pixels}, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &color))) {
        BITMAP bitmap{};
        if (GetObjectW(color, sizeof(bitmap), &bitmap) && bitmap.bmWidth <= 256 && bitmap.bmHeight <= 256) {
            // A zero mask leaves the image's alpha channel in control.
            Bytes bits(((bitmap.bmWidth + 15) / 16) * 2 * bitmap.bmHeight);
            auto mask = CreateBitmap(bitmap.bmWidth, bitmap.bmHeight, 1, 1, bits.data());
            ICONINFO info{TRUE, 0, 0, mask, color};
            HICON result = mask ? CreateIconIndirect(&info) : nullptr;
            if (mask) DeleteObject(mask);
            if (result) {
                DeleteObject(color);
                return result;
            }
        }
        DeleteObject(color);
    }
    SHFILEINFOW info{};
    if (!app(path) && SHGetFileInfoW(path.c_str(), 0, &info, sizeof(info), SHGFI_ICON | SHGFI_LARGEICON))
        return info.hIcon;
    return CopyIcon(LoadIconW(nullptr, IDI_APPLICATION));
}

bool launch(HWND owner, const wstring& path) {
    if (!valid(path)) return false;
    SHELLEXECUTEINFOW se{sizeof(se)};
    se.hwnd = owner;
    se.nShow = SW_SHOWNORMAL;
    se.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
    PIDLIST_ABSOLUTE id = nullptr;
    wstring directory;
    if (app(path)) {
        if (FAILED(SHParseDisplayName(path.c_str(), nullptr, &id, 0, nullptr))) return false;
        se.fMask |= SEE_MASK_IDLIST;
        se.lpIDList = id;
    } else {
        se.lpFile = path.c_str();
        if (extension(path, L".exe")) {
            directory = fs::path(path).parent_path().wstring();
            se.lpDirectory = directory.c_str();
        }
    }
    const bool ok = ShellExecuteExW(&se) != FALSE;
    CoTaskMemFree(id);
    return ok;
}

Paths pick(HWND owner, bool apps) {
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog)))) return {};
    DWORD flags = FOS_NOCHANGEDIR | FOS_NODEREFERENCELINKS | FOS_ALLOWMULTISELECT |
                  FOS_DONTADDTORECENT | (apps ? FOS_ALLNONSTORAGEITEMS :
                      (FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST));
    if (FAILED(dialog->SetOptions(flags))) return {};
    dialog->SetOkButtonLabel(L"添加到 Dock");
    if (apps) {
        // Keep the file picker's last visited directory independent.
        dialog->SetClientGuid(FOLDERID_AppsFolder);
        dialog->SetTitle(L"已安装的应用");
        auto folder = appsFolder();
        if (!folder || FAILED(dialog->SetFolder(folder.Get()))) return {};
    } else {
        const COMDLG_FILTERSPEC filter[] = {
            {L"应用程序和快捷方式", L"*.exe;*.lnk"},
            {L"应用程序", L"*.exe"},
            {L"快捷方式", L"*.lnk"}
        };
        dialog->SetFileTypes(ARRAYSIZE(filter), filter);
        dialog->SetTitle(L"添加应用");
    }
    ComPtr<IShellItemArray> selection;
    if (FAILED(dialog->Show(owner)) || FAILED(dialog->GetResults(&selection))) return {};
    return entries(selection.Get());
}

} // namespace dock

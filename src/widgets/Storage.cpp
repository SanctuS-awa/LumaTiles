#include "Storage.h"
#include <commctrl.h>
#include <algorithm>
#include <cstring>
#include <cwctype>
#include <span>
#include <string_view>
#include <utility>

namespace widgets {
namespace {
namespace fs = std::filesystem;
constexpr wchar_t primary[] = L"widgets.dat";
constexpr wchar_t recovery[] = L"widgets.bak";
constexpr size_t maxTasks = 128, maxChars = 120, maxMonitor = 256, maxCity = 48;
constexpr uint32_t legacyVersion = 0x01574d4c; // LMW + version 1, three cards
constexpr uint32_t fileVersion = 0x02574d4c;   // LMW + version 2, four cards and location
static_assert(std::tuple_size_v<decltype(State::slots)> == 4);
constexpr DWORD maxBytes = 64 * 1024;
using Bytes = std::vector<BYTE>;

std::wstring_view trimmed(std::wstring_view raw) {
    auto blank = [](wchar_t c){ return c == 0x3000 || c == 0xa0 || std::iswspace(c); };
    while (!raw.empty() && blank(raw.front())) raw.remove_prefix(1);
    while (!raw.empty() && blank(raw.back())) raw.remove_suffix(1);
    return raw;
}
bool validLine(std::wstring_view s, size_t limit) {
    if (s.empty() || s.size() > limit) return false;
    for (auto c : s) if (c < 32 || c == 0x2028 || c == 0x2029) return false;
    return WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), int(s.size()),
                               nullptr, 0, nullptr, nullptr) > 0;
}
bool valid(const State& s) {
    if (s.zoom < minZoom || s.zoom > maxZoom) return false;
    if (s.inkMode < 0 || s.inkMode > 2 || s.tasks.size() > maxTasks) return false;
    if (!s.city.empty() && (!validLine(s.city, maxCity) || trimmed(s.city).empty())) return false;
    if (!(s.latitude >= -90 && s.latitude <= 90 &&
          s.longitude >= -180 && s.longitude <= 180)) return false;
    for (const auto& place : s.slots) {
        if (!(place.x >= 0 && place.x <= 1 && place.y >= 0 && place.y <= 1)) return false;
        if (!place.monitor.empty() && !validLine(place.monitor, maxMonitor)) return false;
    }
    for (const auto& task : s.tasks)
        if (!validLine(task.text, maxChars) || trimmed(task.text).empty()) return false;
    return true;
}

// The checksum includes field lengths and version. No object padding or
// implementation-specific bool representations are persisted.
uint32_t checksum(std::span<const BYTE> bytes) {
    uint32_t hash = 2166136261u;
    for (BYTE b : bytes) hash = (hash ^ b) * 16777619u;
    return hash;
}
Bytes encode(const State& s) {
    Bytes result;
    auto put = [&](auto value) {
        auto p = reinterpret_cast<const BYTE*>(&value);
        result.insert(result.end(), p, p + sizeof value);
    };
    auto text = [&](const std::wstring& v) {
        put(uint16_t(v.size()));
        auto p = reinterpret_cast<const BYTE*>(v.data());
        result.insert(result.end(), p, p + sizeof(wchar_t) * v.size());
    };
    put(fileVersion);
    put(uint8_t(s.zoom)); put(uint8_t(s.inkMode));
    put(uint8_t(s.digital)); put(uint8_t(s.locked));
    for (const auto& slot : s.slots) {
        put(uint8_t(slot.visible)); put(uint8_t(slot.placed));
        text(slot.monitor); put(slot.x); put(slot.y);
    }
    put(uint16_t(s.tasks.size()));
    for (const auto& t : s.tasks) { put(uint8_t(t.done)); text(t.text); }
    text(s.city); put(s.latitude); put(s.longitude);
    put(checksum(result));
    return result;
}
bool decode(std::span<const BYTE> bytes, State& state) {
    if (bytes.size() < sizeof(uint32_t)) return false;
    const auto expected = checksum(bytes.first(bytes.size() - sizeof(uint32_t)));
    auto read = [&](void* dst, size_t size) {
        if (size > bytes.size()) return false;
        std::memcpy(dst, bytes.data(), size);
        bytes = bytes.subspan(size);
        return true;
    };
    auto get = [&](auto& value) { return read(&value, sizeof value); };
    auto flag = [&](bool& value) {
        uint8_t v;
        if (!get(v) || v > 1) return false;
        value = v != 0;
        return true;
    };
    auto text = [&](std::wstring& v, size_t limit) {
        uint16_t n;
        if (!get(n) || n > limit) return false;
        v.resize(n);
        return read(v.data(), n * sizeof(wchar_t));
    };
    State s;
    uint32_t version, hash;
    uint8_t zoom, inkMode;
    uint16_t count;
    if (!get(version) || (version != fileVersion && version != legacyVersion)
        || !get(zoom) || !get(inkMode)
        || !flag(s.digital) || !flag(s.locked)) return false;
    s.zoom = zoom; s.inkMode = inkMode;
    // A legacy file inherits only the new card's defaults, never stale output state.
    const size_t slots = version == legacyVersion ? 3 : s.slots.size();
    for (size_t i = 0; i < slots; ++i) {
        auto& slot = s.slots[i];
        if (!flag(slot.visible) || !flag(slot.placed) || !text(slot.monitor, maxMonitor)
            || !get(slot.x) || !get(slot.y)) return false;
    }
    if (!get(count) || count > maxTasks) return false;
    s.tasks.resize(count);
    for (auto& task : s.tasks)
        if (!flag(task.done) || !text(task.text, maxChars)) return false;
    if (version == fileVersion &&
        (!text(s.city, maxCity) || !get(s.latitude) || !get(s.longitude))) return false;
    if (!get(hash) || !bytes.empty() || hash != expected || !valid(s)) return false;
    state = std::move(s);
    return true;
}

bool readState(const fs::path& src, State& state, Bytes* original = nullptr) {
    std::array<BYTE, maxBytes> bytes;
    HANDLE file = CreateFileW(src.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    DWORD count = 0;
    bool ok = GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= maxBytes
        && ReadFile(file, bytes.data(), size.LowPart, &count, nullptr) && count == size.LowPart;
    CloseHandle(file);
    if (!ok || !decode(std::span(bytes.data(), count), state)) return false;
    if (original) original->assign(bytes.data(), bytes.data() + count);
    return true;
}
bool commit(const fs::path& dest, const Bytes& bytes) {
    fs::path tmp = dest;
    tmp += L"." + std::to_wstring(GetCurrentProcessId()) + L"." +
           std::to_wstring(GetTickCount64()) + L".tmp";
    HANDLE file = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD count = 0;
    bool ok = WriteFile(file, bytes.data(), DWORD(bytes.size()), &count, nullptr)
              && count == bytes.size() && FlushFileBuffers(file);
    CloseHandle(file);
    if (ok && MoveFileExW(tmp.c_str(), dest.c_str(),
                          MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFileW(tmp.c_str());
    return false;
}

constexpr int editId = 100, counterId = 101;
struct Editor {
    std::wstring& value;
    bool city;
    HFONT font{};
    size_t limit() const { return city ? maxCity : maxChars; }
    ~Editor() { if (font) DeleteObject(font); }
};

std::wstring_view getInput(HWND dlg, wchar_t (&buffer)[maxChars+1]) {
    auto n = GetDlgItemTextW(dlg, editId, buffer, int(maxChars+1));
    return trimmed({buffer, n});
}
void updateButtons(HWND dlg) {
    auto e = reinterpret_cast<Editor*>(GetWindowLongPtrW(dlg, DWLP_USER));
    wchar_t value[maxChars+1], count[32];
    auto s = getInput(dlg, value);
    const int length = GetWindowTextLengthW(GetDlgItem(dlg, editId));
    EnableWindow(GetDlgItem(dlg, IDOK), length <= int(e->limit()) && validLine(s, e->limit()));
    swprintf_s(count, L"%d / %d", length, int(e->limit()));
    SetDlgItemTextW(dlg, counterId, count);
}
INT_PTR CALLBACK editorProc(HWND dlg, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_INITDIALOG) {
        auto e = reinterpret_cast<Editor*>(lp);
        SetWindowLongPtrW(dlg, DWLP_USER, lp);
        bool adding = e->value.empty();
        SetWindowTextW(dlg, e->city ? L"设置天气城市" : adding ? L"添加待办" : L"编辑待办");
        HWND owner = GetWindow(dlg, GW_OWNER);
        MONITORINFO mi{};
        mi.cbSize = sizeof mi;
        GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTOPRIMARY), &mi);
        RECT anchor{};
        if (!owner || !GetWindowRect(owner, &anchor)) anchor = mi.rcWork;
        const auto dpi = GetDpiForWindow(dlg);
        auto px = [dpi](int v) { return MulDiv(v, int(dpi), 96); };
        const int extra = e->city ? 28 : 0;
        RECT box{0, 0, px(386), px(154 + extra)};
        AdjustWindowRectExForDpi(&box, DWORD(GetWindowLongPtrW(dlg, GWL_STYLE)), FALSE,
                                  DWORD(GetWindowLongPtrW(dlg, GWL_EXSTYLE)), dpi);
        LONG w = box.right - box.left, h = box.bottom - box.top;
        LONG x = std::max(mi.rcWork.left, std::min((anchor.left+anchor.right-w)/2, mi.rcWork.right-w));
        LONG y = std::max(mi.rcWork.top, std::min((anchor.top+anchor.bottom-h)/2, mi.rcWork.bottom-h));
        SetWindowPos(dlg, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
        e->font = CreateFontW(-px(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
        auto child = [&](PCWSTR cls, PCWSTR label, DWORD style, int id, int l, int t, int cx, int cy) {
            auto ctl = CreateWindowExW(id == editId ? WS_EX_CLIENTEDGE : 0, cls, label,
                WS_VISIBLE | WS_CHILD | style, px(l), px(t), px(cx), px(cy), dlg,
                reinterpret_cast<HMENU>(INT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
            SendMessageW(ctl, WM_SETFONT, reinterpret_cast<WPARAM>(e->font), TRUE);
            return ctl;
        };
        child(L"STATIC", e->city ? L"城市名称" : L"待办内容", SS_LEFT, -1, 20, 17, 210, 24);
        child(L"STATIC", L"", SS_RIGHT, counterId, 260, 17, 106, 24);
        auto edit = child(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, editId, 20, 46, 346, 32);
        if (e->city) child(L"STATIC", L"确认后将向 Open-Meteo 查询此城市的天气。",
                           SS_LEFT, -1, 20, 89, 346, 32);
        auto ok = child(L"BUTTON", e->city ? L"确定" : adding ? L"添加" : L"保存", WS_TABSTOP | BS_DEFPUSHBUTTON,
                        IDOK, 188, 103 + extra, 84, 32);
        auto cancel = child(L"BUTTON", L"取消", WS_TABSTOP | BS_PUSHBUTTON, IDCANCEL, 282, 103 + extra, 84, 32);
        if (!edit || !ok || !cancel) { EndDialog(dlg, IDCANCEL); return TRUE; }
        SendMessageW(dlg, DM_SETDEFID, IDOK, 0);
        SendMessageW(edit, EM_SETLIMITTEXT, e->limit(), 0);
        SendMessageW(edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(px(6), px(6)));
        PCWSTR cue = e->city ? L"例如 上海、杭州或 New York" : L"输入一件要做的事";
        SendMessageW(edit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(cue));
        SetWindowTextW(edit, e->value.c_str());
        updateButtons(dlg);
        SendMessageW(edit, EM_SETSEL, 0, -1);
        SetFocus(edit);
        return FALSE;
    }
    if (message == WM_CLOSE) { EndDialog(dlg, IDCANCEL); return TRUE; }
    if (message != WM_COMMAND) return FALSE;
    switch (LOWORD(wp)) {
    case editId:
        if (HIWORD(wp) == EN_CHANGE) updateButtons(dlg);
        return TRUE;
    case IDOK: {
        wchar_t value[maxChars+1];
        auto s = getInput(dlg, value);
        auto e = reinterpret_cast<Editor*>(GetWindowLongPtrW(dlg, DWLP_USER));
        if (GetWindowTextLengthW(GetDlgItem(dlg, editId)) <= int(e->limit()) && validLine(s, e->limit())) {
            e->value.assign(s);
            EndDialog(dlg, IDOK);
        }
        return TRUE;
    }
    case IDCANCEL: EndDialog(dlg, IDCANCEL); return TRUE;
    }
    return FALSE;
}
}

bool loadState(const fs::path& dir, State& state) {
    return !dir.empty() && (readState(dir / primary, state) || readState(dir / recovery, state));
}
bool saveState(const fs::path& dir, const State& state) {
    if (dir.empty() || !valid(state)) return false;
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) return false;
    State old;
    // Never replace a good backup with a partially written or corrupt file.
    // Preserve the exact last readable file, including its version on upgrade.
    Bytes original;
    bool previous = readState(dir / primary, old, &original);
    if (previous && !commit(dir / recovery, original)) return false;
    auto payload = encode(state);
    if (!commit(dir / primary, payload)) return false;
    if (!previous && !readState(dir / recovery, old)) commit(dir / recovery, payload);
    return true;
}
static bool editLine(HWND owner, std::wstring& text, bool city) {
    // Empty template: child controls are sized in physical pixels at dialog DPI.
    struct alignas(4) Template { DLGTEMPLATE dlg; WORD menu, cls, title; } form{};
    form.dlg.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER;
    form.dlg.cx = 215;
    form.dlg.cy = 81;
    Editor e{text, city};
    return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &form.dlg, owner,
                                  editorProc, reinterpret_cast<LPARAM>(&e)) == IDOK;
}
bool editTask(HWND owner, std::wstring& text) { return editLine(owner, text, false); }
bool editCity(HWND owner, std::wstring& text) { return editLine(owner, text, true); }
} // namespace widgets

#include "Storage.h"
#include "TaskTint.h"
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
constexpr uint32_t weatherVersion = 0x02574d4c; // LMW + version 2, four cards and location
constexpr uint32_t musicVersion = 0x03574d4c;   // LMW + version 3, music card and online matching
constexpr uint32_t tintVersion = 0x04574d4c;    // LMW + version 4, reminder tint
constexpr uint32_t fileVersion = 0x05574d4c;    // LMW + version 5, card widths and special dates
constexpr Kind adjustable[] = {Kind::Calendar,Kind::Tasks,Kind::Weather};
constexpr size_t musicSlot = static_cast<size_t>(Kind::Music);
static_assert(musicSlot == 4 && std::tuple_size_v<decltype(State::slots)> == musicSlot + 1);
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
    if (s.taskTint < 0 || s.taskTint >= taskTintCount) return false;
    if (s.doubleWidth[int(Kind::Clock)] || !s.doubleWidth[int(Kind::Music)]) return false;
    if (s.dates.size() > maxDates) return false;
    for (const auto& date : s.dates)
        if (!validDate(date.year,date.month,date.day) || !validLine(date.title,maxDateTitle) ||
            trimmed(date.title).empty()) return false;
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
    // Keep v2-v4 readable by previous releases whenever no fields would be lost.
    const auto& music = s.slots[musicSlot];
    const bool anyVisible = std::any_of(s.slots.begin(), s.slots.begin() + musicSlot,
                                        [](const Slot& slot){return slot.visible;});
    const bool saveDatesAndWidths = s.doubleWidth != defaultWidths || !s.dates.empty();
    const bool saveTint = saveDatesAndWidths || s.taskTint != 0;
    const bool saveMusic = saveTint || s.musicOnline || music.visible != anyVisible || music.placed ||
                           !music.monitor.empty() || music.x != 0 || music.y != 0;
    put(saveDatesAndWidths ? fileVersion : saveTint ? tintVersion : saveMusic ? musicVersion : weatherVersion);
    put(uint8_t(s.zoom)); put(uint8_t(s.inkMode));
    put(uint8_t(s.digital)); put(uint8_t(s.locked));
    for (size_t i = 0; i < (saveMusic ? s.slots.size() : musicSlot); ++i) {
        const auto& slot = s.slots[i];
        put(uint8_t(slot.visible)); put(uint8_t(slot.placed));
        text(slot.monitor); put(slot.x); put(slot.y);
    }
    put(uint16_t(s.tasks.size()));
    for (const auto& t : s.tasks) { put(uint8_t(t.done)); text(t.text); }
    text(s.city); put(s.latitude); put(s.longitude);
    if (saveMusic) put(uint8_t(s.musicOnline));
    if (saveTint) put(uint8_t(s.taskTint));
    if (saveDatesAndWidths) {
        for (Kind kind : adjustable) put(uint8_t(s.isWide(kind)));
        put(uint16_t(s.dates.size()));
        for (const auto& date : s.dates) {
            put(uint16_t(date.year)); put(uint8_t(date.month)); put(uint8_t(date.day));
            text(date.title);
        }
    }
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
    if (!get(version) || (version != fileVersion && version != tintVersion && version != musicVersion &&
                         version != weatherVersion && version != legacyVersion)
        || !get(zoom) || !get(inkMode)
        || !flag(s.digital) || !flag(s.locked)) return false;
    s.zoom = zoom; s.inkMode = inkMode;
    const size_t slots = version == legacyVersion ? 3 : version == weatherVersion ? 4 : s.slots.size();
    for (size_t i = 0; i < slots; ++i) {
        auto& slot = s.slots[i];
        if (!flag(slot.visible) || !flag(slot.placed) || !text(slot.monitor, maxMonitor)
            || !get(slot.x) || !get(slot.y)) return false;
    }
    if (!get(count) || count > maxTasks) return false;
    s.tasks.resize(count);
    for (auto& task : s.tasks)
        if (!flag(task.done) || !text(task.text, maxChars)) return false;
    if (version != legacyVersion &&
        (!text(s.city, maxCity) || !get(s.latitude) || !get(s.longitude))) return false;
    if (version >= musicVersion) {
        if (!flag(s.musicOnline)) return false;
        if (version >= tintVersion) {
            uint8_t value;
            if (!get(value)) return false;
            s.taskTint = value;
        }
        if (version >= fileVersion) {
            for (Kind kind : adjustable) if (!flag(s.doubleWidth[int(kind)])) return false;
            if (!get(count) || count > maxDates) return false;
            s.dates.resize(count);
            for (auto& date : s.dates) {
                uint16_t year;
                uint8_t month,day;
                if (!get(year) || !get(month) || !get(day) || !text(date.title,maxDateTitle)) return false;
                date.year = year; date.month = month; date.day = day;
            }
        }
    } else {
        // An upgrade must not undo "hide all" or opt a user into networking.
        const bool anyVisible = std::any_of(s.slots.begin(), s.slots.begin() + slots,
                                            [](const Slot& slot){return slot.visible;});
        for (size_t i = slots; i < s.slots.size(); ++i) s.slots[i].visible = anyVisible;
        s.musicOnline = false;
    }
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
struct CityEditor {
    std::wstring& value;
    HFONT font{};
    ~CityEditor() { if (font) DeleteObject(font); }
};

std::wstring_view getInput(HWND dlg, wchar_t (&buffer)[maxCity+1]) {
    auto n = GetDlgItemTextW(dlg, editId, buffer, int(maxCity+1));
    return trimmed({buffer, n});
}
void updateButtons(HWND dlg) {
    wchar_t value[maxCity+1], count[32];
    auto s = getInput(dlg, value);
    const int length = GetWindowTextLengthW(GetDlgItem(dlg, editId));
    EnableWindow(GetDlgItem(dlg, IDOK), length <= int(maxCity) && validLine(s, maxCity));
    swprintf_s(count, L"%d / %d", length, int(maxCity));
    SetDlgItemTextW(dlg, counterId, count);
}
INT_PTR CALLBACK editorProc(HWND dlg, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_INITDIALOG) {
        auto e = reinterpret_cast<CityEditor*>(lp);
        SetWindowLongPtrW(dlg, DWLP_USER, lp);
        SetWindowTextW(dlg, L"设置天气城市");
        HWND owner = GetWindow(dlg, GW_OWNER);
        MONITORINFO mi{};
        mi.cbSize = sizeof mi;
        GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTOPRIMARY), &mi);
        RECT anchor{};
        if (!owner || !GetWindowRect(owner, &anchor)) anchor = mi.rcWork;
        const auto dpi = GetDpiForWindow(dlg);
        auto px = [dpi](int v) { return MulDiv(v, int(dpi), 96); };
        RECT box{0, 0, px(386), px(182)};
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
        child(L"STATIC", L"城市名称", SS_LEFT, -1, 20, 17, 210, 24);
        child(L"STATIC", L"", SS_RIGHT, counterId, 260, 17, 106, 24);
        auto edit = child(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, editId, 20, 46, 346, 32);
        child(L"STATIC", L"确认后将向 Open-Meteo 查询此城市的天气。", SS_LEFT, -1, 20, 89, 346, 32);
        auto ok = child(L"BUTTON", L"确定", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK, 188, 131, 84, 32);
        auto cancel = child(L"BUTTON", L"取消", WS_TABSTOP | BS_PUSHBUTTON, IDCANCEL, 282, 131, 84, 32);
        if (!edit || !ok || !cancel) { EndDialog(dlg, IDCANCEL); return TRUE; }
        SendMessageW(dlg, DM_SETDEFID, IDOK, 0);
        SendMessageW(edit, EM_SETLIMITTEXT, maxCity, 0);
        SendMessageW(edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(px(6), px(6)));
        PCWSTR cue = L"例如 上海、杭州或 New York";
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
        wchar_t value[maxCity+1];
        auto s = getInput(dlg, value);
        auto e = reinterpret_cast<CityEditor*>(GetWindowLongPtrW(dlg, DWLP_USER));
        if (GetWindowTextLengthW(GetDlgItem(dlg, editId)) <= int(maxCity) && validLine(s, maxCity)) {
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
bool editCity(HWND owner, std::wstring& text) {
    // Empty template: child controls are sized in physical pixels at dialog DPI.
    struct alignas(4) Template { DLGTEMPLATE dlg; WORD menu, cls, title; } form{};
    form.dlg.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER;
    form.dlg.cx = 215;
    form.dlg.cy = 81;
    CityEditor e{text};
    return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &form.dlg, owner,
                                  editorProc, reinterpret_cast<LPARAM>(&e)) == IDOK;
}
} // namespace widgets

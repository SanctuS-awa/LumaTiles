#pragma once

#include <windows.h>
#include <string>
#include <vector>

namespace dock {

struct AccessibleItem {
    std::wstring label;
    RECT screen;
    bool focused = false;
};

// On this message the host checks generation (lParam) before acting on the
// zero-based item index (wParam). Clients may retain old MSAA snapshots.
inline constexpr UINT accessibleAction = WM_APP + 42;
LRESULT accessible(HWND window, WPARAM wp, LPARAM lp,
                   const std::vector<AccessibleItem>& items, UINT_PTR generation);

} // namespace dock

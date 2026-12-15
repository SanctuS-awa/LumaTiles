#pragma once
#include <windows.h>

namespace fixture {
constexpr wchar_t window[] = L"LumaTiles.SilentTestPlayer";
constexpr wchar_t first[] = L"晚霞慢递";
constexpr wchar_t second[] = L"沿海夜航";
constexpr wchar_t artist[] = L"Luma";
// Sent to this test player's own invisible window. Playback buttons go
// through the actual widget and Windows media transport controls instead.
constexpr UINT freeze = WM_APP + 601, release = freeze + 1, seek = freeze + 2;
}

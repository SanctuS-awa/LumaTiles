#pragma once
#include <windows.h>
#include <span>

namespace dock {
// At most five glass windows, one bit per input slot. A set bit means that
// some glass may still be visible. Call on the per-monitor-aware UI thread.
unsigned visibleGlass(std::span<const HWND> windows) noexcept;
}

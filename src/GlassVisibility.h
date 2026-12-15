#pragma once
#include <windows.h>
#include <span>

namespace dock {
// One bit per input slot, covering the Dock and all widgets. A set bit means that
// some glass may still be visible. Call on the per-monitor-aware UI thread.
unsigned visibleGlass(std::span<const HWND> windows) noexcept;
}

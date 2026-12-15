#pragma once
#include <cstdint>
#include <vector>

namespace dock {
// Top-down opaque BGRA8 background for the settings preview.
std::vector<std::uint32_t> settingsArt(int w,int h,bool dark);
}

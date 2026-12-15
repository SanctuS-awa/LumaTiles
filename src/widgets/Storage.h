#pragma once
#include "Widgets.h"

namespace widgets {
// A failed read or cancelled dialog leaves its argument unchanged.
bool loadState(const std::filesystem::path& dir, State& state);
bool saveState(const std::filesystem::path& dir, const State& state);
bool editTask(HWND owner, std::wstring& text);
bool editCity(HWND owner, std::wstring& text);
}

#pragma once

#include <windows.h>
#include <functional>
#include <string>
#include <vector>

struct IDropTarget;

namespace dock {

struct Config {
    std::vector<std::wstring> paths;
    int size = 1, material = 0;
    std::wstring monitor;
    double x = .5, y = 1.;
    int wallpaperMode = 0; // 0 automatic, 1 power saving, 2 static
    bool hidden = false;
    int iconScale = 0; // Percent from 70 to 140, or 0 to follow the size preset.
    int theme = 0; // 0 follow system, 1 light, 2 dark
    int accent = 0; // Blue, purple, pink, red, orange, yellow, green, graphite.
};

// A successful commit retains the last readable revision. Loading never
// resolves shortcuts, so a temporarily unavailable pin keeps its position.
bool load(const std::wstring& folder, Config&);
bool save(const std::wstring& folder, const Config&);
std::wstring dataFolder();

// Keep the shortcut itself, including the Shell's launch semantics and icon.
std::vector<std::wstring> pick(HWND owner, bool apps);
bool valid(const std::wstring&);
std::wstring label(const std::wstring&);
HICON icon(const std::wstring&, int pixels); // Caller owns the returned icon.
bool launch(HWND owner, const std::wstring&);

// The host owns OleInitialize / RevokeDragDrop. Both points are screen pixels.
using DropCallback = std::function<void(std::vector<std::wstring>, POINT)>;
using PreviewCallback = std::function<void(POINT, bool)>;
IDropTarget* makeDropTarget(DropCallback, PreviewCallback); // Caller owns one COM reference.
bool registerDrop(HWND, DropCallback add, PreviewCallback preview);

} // namespace dock

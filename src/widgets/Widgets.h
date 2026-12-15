#pragma once
#include <windows.h>
#include <cstdint>
#include <array>
#include <vector>
#include <string>
#include <filesystem>

namespace widgets {
enum class Kind : int { Clock=0, Calendar=1, Tasks=2, Weather=3 };
inline constexpr int cardCount=4;
struct WeatherHour {int hour=0, temp=0, code=0; bool day=true;};
struct WeatherView {
    std::wstring city;
    int temp=0, high=0, low=0, code=0;
    bool day=true, valid=false, loading=false;
    std::wstring error;
    std::array<WeatherHour,6> hours{};
};
inline constexpr int side=168, gap=14, wide=side*2+gap;
inline constexpr int minZoom=75, maxZoom=130;
inline constexpr std::array<int,3> zoomPresets{85,100,115};
struct Task { std::wstring text; bool done=false; };
struct Slot {
    bool visible=true;
    bool placed=false;
    std::wstring monitor;
    double x=0, y=0; // Normalized fractions of the available travel
};
struct State {
    std::array<Slot,cardCount> slots{};
    std::wstring city;
    double latitude=0,longitude=0;
    std::vector<Task> tasks;
    int zoom=100; // Requested percent. Layout may fit it to a smaller screen.
    int inkMode=0; // automatic, dark, light (foreground only)
    bool digital=false;
    bool locked=false;
};
struct View {
    Kind kind=Kind::Clock;
    WeatherView weather;
    SYSTEMTIME now{};
    int monthDelta=0;
    int hovered=-1,pressed=-1,focus=-1;
    bool contrast=false;
    bool light=false; // light background, draw dark ink
    int firstTask=0;
    float hover=0,pressure=0;
};
// Task actions are indices into State::tasks; add=1000. Calendar prev/next/today=1001..3. Clock toggle=1004.
enum Action : int { None=-1, Add=1000, Previous, Next, Today, ToggleClock, WeatherCity };
} // widgets

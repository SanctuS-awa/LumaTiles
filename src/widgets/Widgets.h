#pragma once
#include <windows.h>
#include <cstdint>
#include <array>
#include <vector>
#include <string>
#include <filesystem>
#include "../music/Model.h"

namespace widgets {
enum class Kind : int { Clock=0, Calendar=1, Tasks=2, Weather=3, Music=4 };
inline constexpr int cardCount=5;
struct MusicView {
    luma::Track track;
    std::shared_ptr<const luma::Lines> lyrics;
    int current=-1;
    int64_t timeMs=0;
    int64_t durationMs=0;
    std::wstring status;
    bool online=false;
};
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
struct SpecialDate {
    int year,month,day;
    std::wstring title;
    bool operator==(const SpecialDate&) const = default;
};
inline constexpr int maxDates=128,maxDateTitle=60;
inline constexpr bool validDate(int year,int month,int day){
    constexpr int days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    const bool leap=year%4==0&&(year%100!=0||year%400==0);
    return year>=1601&&year<=9999&&month>=1&&month<=12&&day>=1&&
           day<=days[month-1]+(month==2&&leap);
}
inline constexpr std::array<bool,cardCount> defaultWidths{false,false,true,true,true};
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
    bool musicOnline=false;
    int taskTint=0;
    std::vector<SpecialDate> dates;
    std::array<bool,cardCount> doubleWidth=defaultWidths;
    bool isWide(Kind kind) const {
        return kind==Kind::Music||(kind!=Kind::Clock&&doubleWidth[int(kind)]);
    }
};
struct TaskEffect {
    int id;
    ULONGLONG start;
    float progress;
};
struct TaskEntry {
    int task=-1;
    bool active=false,caret=false,valid=false;
    std::wstring text;
    int first=0,last=0,cursor=0,scroll=0;
};
struct View {
    Kind kind=Kind::Clock;
    bool wideCard=false;
    WeatherView weather;
    MusicView music;
    SYSTEMTIME now{};
    int monthDelta=0;
    int hovered=-1,pressed=-1,focus=-1;
    bool contrast=false;
    bool light=false; // light background, draw dark ink
    int firstTask=0;
    TaskEntry entry;
    std::vector<TaskEffect> effects;
    float hover=0,pressure=0;
};
// Task actions are indices into State::tasks; add=1000. Calendar prev/next/today=1001..3. Clock toggle=1004.
enum Action : int { None=-1, Add=1000, Previous, Next, Today, ToggleClock, WeatherCity,
                    MusicPrev, MusicPlay, MusicNext, MusicLyrics, TaskSave, TaskCancel };
} // widgets

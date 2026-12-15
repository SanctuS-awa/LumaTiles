#pragma once
#include <windows.h>
#include <cstdint>
#include <array>
#include <vector>
#include <string>
#include <filesystem>
#include "../music/Model.h"
#include "Telemetry.h"

namespace widgets {
enum class Kind : int { Clock=0, Calendar=1, Tasks=2, Weather=3, Music=4, System=5, Battery=6 };
// Five legacy slots have a fixed position in widgets.dat. New kinds are
// optional instances, so an upgrade does not add or reshuffle desktop cards.
inline constexpr int cardCount=5,kindCount=7;
inline constexpr bool resizable(Kind kind){return kind!=Kind::Clock&&kind!=Kind::Music;}
inline constexpr int maxCards=23, maxProfiles=12, maxProfileName=24;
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
    bool operator==(const Slot&) const = default;
};
struct Extra {
    Kind kind=Kind::Clock;
    Slot slot;
    bool wideCard=false,digital=false;
    std::wstring city;
    double latitude=0,longitude=0;
    bool operator==(const Extra&) const = default;
};
struct Stack {
    std::vector<int> members; // Ordered indices into this layout's slots and extras.
    int active=0; // Page offset. Only members[active] can be visible.
    bool automatic=true;
    bool operator==(const Stack&) const = default;
};
// A layout never contains user content, media permissions or other profiles.
struct Profile {
    std::wstring name;
    std::array<Slot,cardCount> slots{};
    std::array<bool,cardCount> doubleWidth=defaultWidths;
    bool digital=false;
    int zoom=100;
    bool locked=false;
    std::wstring city;
    double latitude=0,longitude=0;
    std::vector<Extra> extras;
    std::vector<Stack> stacks;
    bool operator==(const Profile&) const = default;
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
    std::vector<Extra> extras;
    std::vector<Profile> profiles;
    std::vector<Stack> stacks;
    Profile capture(const std::wstring& name) const {
        return {name,slots,doubleWidth,digital,zoom,locked,city,latitude,longitude,extras,stacks};
    }
    void apply(const Profile& p) {
        slots=p.slots; doubleWidth=p.doubleWidth; digital=p.digital;
        zoom=p.zoom; locked=p.locked;
        city=p.city; latitude=p.latitude; longitude=p.longitude;
        extras=p.extras; stacks=p.stacks;
    }
    Slot& slot(int index) {
        return index<cardCount?slots.at(index):extras.at(index-cardCount).slot;
    }
    const Slot& slot(int index) const {
        return index<cardCount?slots.at(index):extras.at(index-cardCount).slot;
    }
    int stackOf(int index) const {
        for(int group=0;group<int(stacks.size());++group)
            for(int member:stacks[group].members)if(member==index)return group;
        return -1;
    }
    Kind kindAt(int index) const {
        return index<cardCount?Kind(index):extras.at(index-cardCount).kind;
    }
    bool wideAt(int index) const {
        return index<cardCount?isWide(Kind(index)):extras.at(index-cardCount).wideCard;
    }
    bool digitalAt(int index) const {
        return index<cardCount?digital:extras.at(index-cardCount).digital;
    }
    const std::wstring& cityAt(int index) const {
        return index<cardCount?city:extras.at(index-cardCount).city;
    }
    bool anyVisible() const {
        for(const auto& s:slots)if(s.visible)return true;
        for(const auto& e:extras)if(e.slot.visible)return true;
        return false;
    }
    bool isWide(Kind kind) const {
        if(int(kind)>=cardCount)return kind==Kind::System;
        return kind==Kind::Music||(kind!=Kind::Clock&&doubleWidth[int(kind)]);
    }
};
// The v8 reader also accepts historical groups so they can be migrated.
inline bool acceptsStack(const State& state,const std::vector<int>& members){
    if(members.size()<2||members.size()>maxCards)return false;
    std::array<bool,maxCards> seen{};
    for(int i:members){
        if(i<0||i>=maxCards||i>=cardCount+int(state.extras.size())||seen[i])return false;
        seen[i]=true;
        if(state.wideAt(i)!=state.wideAt(members.front()))return false;
    }
    const int first=members[0],second=members[1];
    const auto a=state.kindAt(first),b=state.kindAt(second);
    if(a==Kind::Weather){
        for(int i:members){
            if(state.kindAt(i)!=Kind::Weather)return false;
            const auto& name=state.cityAt(i);
            if(name.empty())continue; // A new preset can have unconfigured pages.
            for(int j:members){
                if(j==i)break;
                if(CompareStringOrdinal(name.c_str(),-1,state.cityAt(j).c_str(),-1,TRUE)==CSTR_EQUAL)
                    return false;
            }
        }
        return true;
    }
    if(members.size()!=2)return false;
    if(a==Kind::Clock&&b==Kind::Clock)
        return !state.wideAt(first)&&state.digitalAt(first)!=state.digitalAt(second);
    return (a==Kind::System&&b==Kind::Battery)||(a==Kind::Battery&&b==Kind::System)||
           (a==Kind::Calendar&&b==Kind::Tasks)||(a==Kind::Tasks&&b==Kind::Calendar);
}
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
    bool editing=false,digital=false;
    TelemetryView telemetry;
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

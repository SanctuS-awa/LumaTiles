#pragma once
#include "Widgets.h"
#include <algorithm>

namespace widgets {
struct StackTiming {
    ULONGLONG holdUntil=0;
    void manual(ULONGLONG now){holdUntil=now+300000;}
};

// Recompute from the current reading, including at startup, after a manual
// hold or on resume. AC alone can mean charge limiting or a full battery.
inline Kind devicePage(const SYSTEM_POWER_STATUS& power,Kind current){
    if(power.BatteryFlag==BATTERY_FLAG_UNKNOWN)return current;
    if((power.BatteryFlag&BATTERY_FLAG_NO_BATTERY)||power.BatteryLifePercent==100)return Kind::System;
    const bool charging=power.ACLineStatus!=AC_LINE_OFFLINE&&
        (power.BatteryFlag&BATTERY_FLAG_CHARGING)!=0;
    if(charging||power.BatteryLifePercent<20)return Kind::Battery;
    return power.BatteryLifePercent>100?current:Kind::System;
}

inline Kind agendaPage(const State& s,const SYSTEMTIME& today){
    for(const auto& d:s.dates)
        if(d.year==today.wYear&&d.month==today.wMonth&&d.day==today.wDay)return Kind::Calendar;
    for(const auto& t:s.tasks)if(!t.done)return Kind::Tasks;
    return Kind::Calendar;
}
} // namespace widgets

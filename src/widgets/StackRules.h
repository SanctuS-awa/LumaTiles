#pragma once
#include "Widgets.h"
#include <algorithm>

namespace widgets {
// Decisions are independent of HWND lifetime and rendering. A power event
// during a manual hold is consumed, not replayed five minutes later.
struct StackTiming {
    ULONGLONG holdUntil=0,plugUntil=0;
    int line=-1;
    void manual(ULONGLONG now){holdUntil=now+300000;plugUntil=0;}
    Kind device(ULONGLONG now,int ac,int percent,bool present){
        if(present&&line==0&&ac==1&&now>=holdUntil)plugUntil=now+8000;
        if(ac==0||!present)plugUntil=0;
        if(ac==0||ac==1)line=ac;
        const bool low=percent>=0&&percent<20;
        return present&&(low||now<plugUntil)?Kind::Battery:Kind::System;
    }
};

inline Kind agendaPage(const State& s,const SYSTEMTIME& today){
    for(const auto& d:s.dates)
        if(d.year==today.wYear&&d.month==today.wMonth&&d.day==today.wDay)return Kind::Calendar;
    for(const auto& t:s.tasks)if(!t.done)return Kind::Tasks;
    return Kind::Calendar;
}
} // namespace widgets

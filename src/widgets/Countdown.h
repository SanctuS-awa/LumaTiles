#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace widgets {

enum class TimerPhase { Ready=1, Running, Paused, Done };
struct TimerFace {
    TimerPhase phase=TimerPhase::Ready;
    int seconds=300, duration=300;
    bool active() const {return phase==TimerPhase::Running||phase==TimerPhase::Paused;}
    bool operator==(const TimerFace&) const = default;
};

// One per application. The clock page and the saved layouts only decide
// where to display it. All time inputs are milliseconds.
class Countdown {
    TimerPhase phase=TimerPhase::Ready;
    int duration=initial, held=initial;
    uint64_t deadline=0;

    int remaining(uint64_t now) const {
        if(phase!=TimerPhase::Running)return held;
        return deadline<=now?0:int(std::min<uint64_t>(deadline-now,duration));
    }
public:
    static constexpr int initial=5*60000, minimum=1000, maximum=24*3600000-1000;
    TimerFace face(uint64_t now) const {
        return {phase,(remaining(now)+999)/1000,duration/1000};
    }
    // Use a monotonic deadline even across lock and sleep. No periodic writes,
    // and no per-second timer when another page is in front.
    int wakeIn(uint64_t now,bool visible) const {
        if(phase!=TimerPhase::Running)return 0;
        const int left=std::max(1,remaining(now));
        return visible?1+(left-1)%1000:left;
    }
    bool expire(uint64_t now){
        if(phase!=TimerPhase::Running||now<deadline)return false;
        held=0;
        phase=TimerPhase::Done;
        return true;
    }
    void toggle(uint64_t now){
        if(phase==TimerPhase::Running){
            held=remaining(now);
            phase=held?TimerPhase::Paused:TimerPhase::Done;
        }else{
            deadline=now+(phase==TimerPhase::Paused?held:duration);
            phase=TimerPhase::Running;
        }
    }
    void reset(){
        if(phase==TimerPhase::Ready)duration=initial;
        phase=TimerPhase::Ready;
        held=duration;
    }
    bool configure(int seconds){
        if(seconds<1||seconds>maximum/1000||phase==TimerPhase::Paused||phase==TimerPhase::Running)return false;
        duration=held=seconds*1000;
        phase=TimerPhase::Ready;
        return true;
    }
    static int roll(int total,int column,int steps){
        constexpr int factors[]={3600,60,1};
        if(column<0||column>2)return total;
        const int modulo=column==0?24:60,unit=factors[column];
        const int before=total/unit%modulo;
        const int after=(before+steps%modulo+modulo)%modulo;
        return total+(after-before)*unit;
    }

    // Only the elapsed time *outside* the process uses the UTC clock. A
    // backward clock correction must never increase the saved time left.
    using Record=std::array<uint64_t,6>;
    static constexpr uint64_t signature=0x014d544c;
    static uint64_t checksum(const Record& r){
        uint64_t hash=14695981039346656037ULL;
        for(std::size_t i=0;i+1<r.size();++i)hash=(hash^r[i])*1099511628211ULL;
        return hash;
    }
    Record snapshot(uint64_t now,uint64_t utc) const {
        Record r{signature,uint64_t(phase),uint64_t(duration),uint64_t(remaining(now)),utc};
        r.back()=checksum(r);
        return r;
    }
    bool restore(const Record& r,uint64_t now,uint64_t utc){
        if(r[0]!=signature||r.back()!=checksum(r)||r[1]<uint64_t(TimerPhase::Ready)||
           r[1]>uint64_t(TimerPhase::Done)||r[2]<minimum||r[2]>maximum||
           r[2]%1000||r[3]>r[2])return false;
        const auto mode=TimerPhase(r[1]);
        if((mode==TimerPhase::Ready&&r[3]!=r[2])||
           (mode==TimerPhase::Paused&&!r[3])||(mode==TimerPhase::Done&&r[3]))return false;
        phase=mode;
        duration=int(r[2]);
        held=int(r[3]);
        const uint64_t elapsed=utc>r[4]?utc-r[4]:0;
        deadline=now+(elapsed>=r[3]?0:r[3]-elapsed);
        return true;
    }
};
} // namespace widgets

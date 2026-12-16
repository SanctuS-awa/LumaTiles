#pragma once

namespace dock {
// Modern Standby, session lock and display blanking may arrive in any order.
// An automatic background wake by itself does not imply a visible desktop.
struct DesktopPower {
    enum class Event { Lock, Unlock, Suspend, Resume, UserResume, ScreenOff, ScreenOn };
    bool locked=false,suspended=false,displayOff=false;
    bool paused() const {return locked||suspended||displayOff;}
    bool update(Event event){
        const bool wasPaused=paused();
        switch(event){
        case Event::Lock: locked=true; break;
        case Event::Unlock: locked=false;displayOff=false;break;
        case Event::Suspend: suspended=true;break;
        case Event::Resume: suspended=false;break;
        case Event::UserResume: suspended=false;displayOff=false;break;
        case Event::ScreenOff: displayOff=true;break;
        case Event::ScreenOn: displayOff=false;break;
        }
        return wasPaused!=paused();
    }
};
} // namespace dock

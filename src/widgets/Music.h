#pragma once
#include "Widgets.h"
#include "../music/Monitor.h"
#include "../music/Lyrics.h"
#include "../music/Corrections.h"

namespace widgets {
struct App;
struct MusicController {
    bool synthetic=false,liveTest=false,enableOnline=false;
    void sync(App&);
    void stop(App&);
    void poll(App&);
    void action(App&,int action,HWND owner);
    void setCoverMode(App&,bool cover);
    std::wstring summary(const App&) const;

private:
    luma::Monitor monitor;
    luma::Lyrics lookup;
    luma::Corrections corrections;
    luma::Correction correction;
    int64_t sessionOffset=0;
    bool started=false,loaded=false;
    bool covered=false;
    unsigned visibleMask=0;
    ULONGLONG nextVisibility=0;
    void request(App&);
    void options(App&, HWND owner);
    void changeOnline(App&, HWND owner);
};
}

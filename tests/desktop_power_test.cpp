#include "DesktopPower.h"
#include <iostream>
#define CHECK(expr) do{if(!(expr)){std::cerr<<"Failure at "<<__LINE__<<" "<<#expr<<'\n';return 1;}}while(false)

int main(){
    dock::DesktopPower state;
    using Event=dock::DesktopPower::Event;
    CHECK(!state.paused());
    CHECK(!state.update(Event::ScreenOn));
    CHECK(state.update(Event::ScreenOff));
    CHECK(!state.update(Event::ScreenOff));
    CHECK(!state.update(Event::Suspend));
    CHECK(!state.update(Event::Resume));
    CHECK(state.paused());
    CHECK(state.update(Event::ScreenOn));
    CHECK(!state.paused());
    CHECK(state.update(Event::Lock));
    CHECK(!state.update(Event::ScreenOff));
    CHECK(!state.update(Event::Suspend));
    CHECK(!state.update(Event::UserResume));
    CHECK(state.paused());
    CHECK(state.update(Event::Unlock));
    CHECK(!state.paused());
    CHECK(state.update(Event::Suspend));
    CHECK(!state.update(Event::ScreenOn));
    CHECK(state.paused());
    CHECK(state.update(Event::Resume));
    CHECK(!state.update(Event::UserResume));
    CHECK(!state.paused());
    CHECK(state.update(Event::ScreenOff));
    CHECK(state.update(Event::ScreenOn));
    CHECK(!state.paused());
}

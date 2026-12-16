#include "Countdown.h"
#include "DetailMotion.h"
#include <iostream>
using namespace widgets;
#define CHECK(...) do{if(!(__VA_ARGS__)){std::cerr<<"Failure at "<<__LINE__<<" "<<#__VA_ARGS__<<'\n';return 1;}}while(false)

int main(){
    DetailMotion motion;
    CHECK(!motion.tick(.03f,false)&&motion.value()==0);
    motion.open=true;
    CHECK(motion.tick(.16f,false)&&motion.value()==.5f);
    motion.open=false;
    CHECK(motion.tick(.08f,false)&&motion.value()==.15625f);
    motion.open=true;
    CHECK(motion.tick(.08f,false)&&motion.value()==.5f);
    CHECK(!motion.tick(.5f,false)&&motion.value()==1);
    motion.open=false;
    CHECK(!motion.tick(0,true)&&motion.value()==0);
    Countdown timer;
    CHECK(timer.face(0)==TimerFace{TimerPhase::Ready,300,300});
    CHECK(!timer.wakeIn(0,true)&&!timer.wakeIn(0,false));
    CHECK(!timer.configure(0)&&!timer.configure(86400));
    CHECK(timer.configure(86399)&&timer.face(0).seconds==86399);
    CHECK(Countdown::roll(86399,0,1)==3599);
    CHECK(Countdown::roll(0,1,-1)==3540);
    CHECK(Countdown::roll(59,2,1)==0);
    CHECK(Countdown::roll(0,2,15)==15);
    CHECK(timer.configure(15));

    // Irregular ticks and slow frames do not accumulate countdown drift.
    timer.toggle(1700);
    CHECK(timer.face(1700)==TimerFace{TimerPhase::Running,15,15});
    CHECK(timer.wakeIn(1731,true)==969&&timer.wakeIn(1731,false)==14969);
    CHECK(timer.face(5700).seconds==11&&timer.face(5701).seconds==11);
    timer.toggle(5701);
    CHECK(timer.face(50000)==TimerFace{TimerPhase::Paused,11,15});
    CHECK(!timer.wakeIn(50000,true)&&!timer.expire(50000));
    const auto paused=timer.snapshot(50000,100000);
    Countdown restarted;
    CHECK(restarted.restore(paused,70000,10000000));
    CHECK(restarted.face(70000)==TimerFace{TimerPhase::Paused,11,15});
    restarted.toggle(90000);
    CHECK(restarted.wakeIn(90000,true)==999&&restarted.wakeIn(90000,false)==10999);
    CHECK(!restarted.expire(100998)&&restarted.expire(100999)&&!restarted.expire(101000));
    CHECK(!restarted.wakeIn(101000,true));
    CHECK(restarted.face(101000)==TimerFace{TimerPhase::Done,0,15});
    CHECK(timer.restore(restarted.snapshot(101000,111000),0,122000));
    CHECK(!timer.expire(123000));

    // Restart in the middle of an interval, including after a reboot where
    // the monotonic clock starts at a different point.
    timer.toggle(110000);
    const auto running=timer.snapshot(114100,240000);
    CHECK(restarted.restore(running,100,247400));
    CHECK(restarted.wakeIn(100,false)==3500);
    CHECK(!restarted.expire(3599)&&restarted.expire(3600));
    CHECK(restarted.restore(running,100,300000));
    CHECK(restarted.expire(100)&&!restarted.expire(200));
    CHECK(restarted.restore(running,100,210000));
    CHECK(restarted.wakeIn(100,false)==10900);

    timer.reset();
    CHECK(timer.face(0)==TimerFace{TimerPhase::Ready,15,15});
    CHECK(timer.configure(600));
    timer.toggle(5);
    CHECK(!timer.configure(900));
    CHECK(timer.wakeIn(505,false)==599500);
    timer.toggle(1005);
    CHECK(!timer.configure(300));
    CHECK(timer.face(360000)==TimerFace{TimerPhase::Paused,599,600});
    timer.reset();
    CHECK(timer.face(360000).seconds==600);
    timer.reset();
    CHECK(timer.face(360000)==TimerFace{});

    auto corrupt=running;
    corrupt[1]=99;
    CHECK(!timer.restore(corrupt,0,0));
    corrupt[5]=Countdown::checksum(corrupt);
    CHECK(!timer.restore(corrupt,0,0));
    corrupt=running;
    corrupt[3]=corrupt[2]+1;
    corrupt[5]=Countdown::checksum(corrupt);
    CHECK(!timer.restore(corrupt,0,0));
    CHECK(timer.face(0)==TimerFace{});
}

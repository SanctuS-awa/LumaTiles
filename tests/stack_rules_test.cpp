#include "StackRules.h"
#include <iostream>
using namespace widgets;
#define CHECK(test) do{if(!(test)){std::cerr<<"Failure at "<<__LINE__<<" "<<#test<<'\n';return 1;}}while(false)
int main(){
    StackTiming t;
    SYSTEM_POWER_STATUS p{};
    p.BatteryLifePercent=20;
    CHECK(devicePage(p,Kind::Battery)==Kind::System);
    p.BatteryLifePercent=19;
    CHECK(devicePage(p,Kind::System)==Kind::Battery);
    p.BatteryLifePercent=75;
    p.ACLineStatus=AC_LINE_ONLINE;
    p.BatteryFlag=BATTERY_FLAG_CHARGING|BATTERY_FLAG_HIGH;
    CHECK(devicePage(p,Kind::System)==Kind::Battery);
    CHECK(devicePage(p,Kind::Battery)==Kind::Battery);
    p.ACLineStatus=AC_LINE_OFFLINE;
    CHECK(devicePage(p,Kind::Battery)==Kind::System);
    p.ACLineStatus=AC_LINE_ONLINE;
    p.BatteryFlag=BATTERY_FLAG_HIGH;
    CHECK(devicePage(p,Kind::Battery)==Kind::System);
    p.BatteryLifePercent=100;
    CHECK(devicePage(p,Kind::Battery)==Kind::System);
    p.BatteryFlag=BATTERY_FLAG_HIGH|BATTERY_FLAG_CHARGING;
    CHECK(devicePage(p,Kind::Battery)==Kind::System);
    p.BatteryFlag=BATTERY_FLAG_UNKNOWN;
    CHECK(devicePage(p,Kind::Battery)==Kind::Battery);
    CHECK(devicePage(p,Kind::System)==Kind::System);
    p.BatteryLifePercent=255;
    p.BatteryFlag=0;
    CHECK(devicePage(p,Kind::Battery)==Kind::Battery);
    p.BatteryFlag=BATTERY_FLAG_NO_BATTERY;
    CHECK(devicePage(p,Kind::Battery)==Kind::System);
    t.manual(9000);
    CHECK(t.holdUntil==309000);
    State s;
    SYSTEMTIME date{2026,12,0,15};
    CHECK(agendaPage(s,date)==Kind::Calendar);
    s.tasks.push_back({L"待办"});
    CHECK(agendaPage(s,date)==Kind::Tasks);
    s.dates.push_back({2026,12,15,L"特殊日期"});
    CHECK(agendaPage(s,date)==Kind::Calendar);
    date.wDay++;
    CHECK(agendaPage(s,date)==Kind::Tasks);
    s.tasks[0].done=true;
    CHECK(agendaPage(s,date)==Kind::Calendar);
    return 0;
}

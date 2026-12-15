#include "StackRules.h"
#include <iostream>
using namespace widgets;
#define CHECK(test) do{if(!(test)){std::cerr<<"Failure at "<<__LINE__<<" "<<#test<<'\n';return 1;}}while(false)
int main(){
    StackTiming t;
    CHECK(t.device(100,0,20,true)==Kind::System);
    CHECK(t.device(200,0,19,true)==Kind::Battery);
    CHECK(t.device(300,1,21,true)==Kind::Battery);
    CHECK(t.device(8299,1,100,true)==Kind::Battery);
    CHECK(t.device(8300,1,100,true)==Kind::System);
    CHECK(t.device(8500,0,255,true)==Kind::System);
    CHECK(t.device(8900,1,1,false)==Kind::System);
    t.manual(9000);
    CHECK(t.holdUntil==309000);
    t.device(9100,0,35,true);
    CHECK(t.device(10000,1,35,true)==Kind::System);
    CHECK(t.plugUntil==0);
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

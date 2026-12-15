#include "../src/widgets/FixedStacks.h"
#include "../src/widgets/Storage.h"
#include <iostream>

using namespace widgets;
namespace fs=std::filesystem;
#define CHECK(...) do { if(!(__VA_ARGS__)){std::cerr<<"Failed at "<<__LINE__<<": "<<#__VA_ARGS__<<'\n';return 1;} } while(false)

namespace {
bool canonical(const State& s){
    if(s.stacks.size()!=4||s.stacks[0].members!=std::vector<int>{0,7}||
       s.stacks[1].members!=std::vector<int>{1,2}||s.stacks[3].members!=std::vector<int>{5,6}||
       s.stacks[0].automatic||!s.stacks[1].automatic||s.stacks[2].automatic||!s.stacks[3].automatic)
        return false;
    const auto& weather=s.stacks[2].members;
    if(weather.size()<2||weather[0]!=3||weather.size()+7>maxCards||
       weather.size()+7!=s.extras.size()+cardCount)return false;
    for(int i=1;i<int(weather.size());++i)if(weather[i]!=7+i)return false;
    for(const auto& g:s.stacks){
        if(!acceptsStack(s,g.members)||g.active<0||g.active>=int(g.members.size()))return false;
        auto anchor=s.slot(g.members[g.active]);
        anchor.visible=false;
        for(int i:g.members)if(i!=g.members[g.active]&&s.slot(i)!=anchor)return false;
    }
    return !s.digitalAt(0)&&s.digitalAt(7)&&s.stackOf(4)<0&&
           s.kindAt(5)==Kind::System&&s.kindAt(6)==Kind::Battery;
}
bool stable(State s){
    auto initial=s.capture(L"");
    auto profiles=s.profiles;
    useFixedStacks(s);
    return canonical(s)&&s.capture(L"")==initial&&s.profiles==profiles;
}
}

int main(){
    State fresh;
    useFixedStacks(fresh);
    CHECK(stable(fresh));
    CHECK(fresh.slot(0).visible&&fresh.slot(1).visible&&fresh.slot(3).visible&&fresh.slot(4).visible);
    CHECK(!fresh.slot(5).visible&&!fresh.slot(6).visible);
    CHECK(fresh.wideAt(1)&&fresh.wideAt(2)&&fresh.extras.size()==4);
    CHECK(fresh.city.empty()&&fresh.cityAt(8).empty());

    // A pre-stack profile with a placed digital clock and a single compact reminder.
    State classic;
    classic.digital=true;
    classic.slot(1).visible=false;
    classic.doubleWidth[2]=false;
    classic.slot(2)={true,true,L"旧屏",.45,.15};
    classic.slot(0)={true,true,L"旧屏",.24,.74};
    classic.zoom=85;
    classic.locked=true;
    classic.extras.push_back({Kind::System,{true,true,L"旧屏",.45,.7},true});
    const auto classicProfile=classic.capture(L"旧布局");
    useFixedStacks(classic);
    CHECK(stable(classic)&&classic.slot(7)==classicProfile.slots[0]);
    CHECK(classic.slot(2)==classicProfile.slots[2]&&!classic.wideAt(1)&&!classic.wideAt(2));
    CHECK(classic.slot(5).visible&&classic.wideAt(5)&&classic.wideAt(6));

    State mixed;
    mixed.zoom=115;mixed.inkMode=2;mixed.musicOnline=true;mixed.taskTint=2;
    mixed.tasks={{L"浇水",true},{L"取快递",false}};
    mixed.dates={{2028,2,29,L"特殊日期"}};
    mixed.doubleWidth[1]=true;
    mixed.city=L"杭州";mixed.latitude=30;mixed.longitude=120;
    for(auto& slot:mixed.slots)slot.visible=false;
    mixed.slot(2)={true,true,L"东",.75,.41};
    mixed.extras={
        {Kind::Clock,{true,true,L"北",.1,.2},false,true},
        {Kind::Battery,{true,true,L"北",.4,.6},true},
        {Kind::Weather,{true,true,L"南",.5,.25},true,false,L"南昌",28,115},
        {Kind::Weather,{false},false,false,L"杭州",30,120},
        {Kind::Weather,{false},false,false,L"杭州",31,121},
        {Kind::System,{false},true},
        {Kind::Music,{true,true,L"西",0,1},true},
        {Kind::Calendar,{true,true,L"西",0,.5}}
    };
    mixed.stacks={{{5,0},0,false},{{2,1},0,false},{{7,3},0,false},{{6,10},0,false}};
    auto hidden=mixed.capture(L"全隐藏");
    for(auto& slot:hidden.slots)slot.visible=false;
    for(auto& extra:hidden.extras)extra.slot.visible=false;
    mixed.profiles={classicProfile,hidden};
    const auto before=mixed;
    useFixedStacks(mixed);
    CHECK(stable(mixed)&&mixed.zoom==115&&mixed.inkMode==2&&mixed.musicOnline&&mixed.taskTint==2);
    CHECK(mixed.tasks.size()==2&&mixed.tasks.front().text==L"浇水"&&mixed.tasks.front().done&&
          mixed.tasks.back().text==L"取快递"&&!mixed.tasks.back().done&&mixed.dates==before.dates);
    CHECK(mixed.slot(7)==before.slot(5)&&mixed.slot(6)==before.slot(6)&&mixed.slot(2)==before.slot(2));
    CHECK(mixed.slot(4)==before.slot(11)&&mixed.slot(8)==before.slot(7));
    CHECK(mixed.stacks[2].members==std::vector<int>{3,8,9});
    CHECK(mixed.city==L"杭州"&&mixed.latitude==30&&mixed.longitude==120);
    CHECK(mixed.cityAt(8)==L"南昌"&&mixed.extras[3].latitude==28&&mixed.extras[3].longitude==115);
    CHECK(mixed.cityAt(9)==L"杭州 (2)"&&mixed.extras[4].latitude==31&&mixed.extras[4].longitude==121);
    CHECK(mixed.profiles[0]==classic.capture(L"旧布局"));
    State restored;
    restored.apply(mixed.profiles[1]);
    CHECK(!restored.anyVisible()&&restored.stacks==mixed.stacks&&stable(restored));
    restored.extras[3].city.clear();
    restored.extras[3].latitude=restored.extras[3].longitude=0;
    CHECK(stable(restored));

    // Exercise every previous slot with a distinct city, including a label
    // whose UTF-16 surrogate pair straddles the suffix truncation boundary.
    State full;
    full.city=std::wstring(43,L'城')+L"🌏长名";
    for(int i=1;i<=15;++i)full.extras.push_back({Kind::Weather,{false},false,false,
        i==1?full.city:L"城市"+std::to_wstring(i),double(i),double(-i)});
    mixed.profiles.push_back(full.capture(L"城市"));
    const auto dir=fs::temp_directory_path()/(L"LumaTiles-fixed-"+std::to_wstring(GetCurrentProcessId())+
                                            L"-"+std::to_wstring(GetTickCount64()));
    CHECK(fs::create_directory(dir));
    CHECK(saveState(dir,mixed)&&loadState(dir,restored));
    useFixedStacks(restored);
    full.apply(restored.profiles.back());
    CHECK(stable(full)&&full.stacks[2].members.size()==16);
    CHECK(full.cityAt(8).size()<=48&&full.cityAt(8)!=full.city);
    CHECK(full.cityAt(22)==L"城市15"&&full.extras.back().longitude==-15);
    CHECK(saveState(dir,restored)&&loadState(dir,mixed));
    CHECK(stable(mixed)&&mixed.profiles==restored.profiles&&mixed.capture(L"")==restored.capture(L""));
    CHECK(mixed.tasks.size()==2&&mixed.dates==before.dates&&mixed.musicOnline);
    fs::remove(dir/L"widgets.dat");
    fs::remove(dir/L"widgets.bak");
    fs::remove(dir);
    return 0;
}

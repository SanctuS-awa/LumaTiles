#include "App.h"

namespace widgets {
namespace {
bool validGroup(const State& s,int group){
    return group>=0&&group<int(s.stacks.size());
}
StackTiming& timing(App& app,const Stack& group){
    return app.cards[group.members.front()].timing;
}
}

int App::activeCard(int index)const{
    const int g=state.stackOf(index);
    if(g<0)return index;
    const auto& group=state.stacks[g];
    return group.members[group.active];
}
bool App::shown(int index)const{
    return index>=0&&index<int(cards.size())&&state.slot(activeCard(index)).visible;
}
bool App::displayDigital()const{return state.digitalAt(activeCard(0));}

void App::syncStacks(){
    for(const auto& group:state.stacks){
        const int live=group.members[group.active];
        for(int i:group.members)if(i!=live){
            state.slot(i)=state.slot(live);
            state.slot(i).visible=false;
        }
    }
}
void App::resizeStack(int index,bool large){
    const int g=state.stackOf(index);
    if(g<0)cards[index].wideFlag()=large;
    else for(int member:state.stacks[g].members)cards[member].wideFlag()=large;
}
void App::toggleGroup(int index,HWND owner){
    if(!awake||locked||modal||index<0||index>=int(cards.size()))return;
    const int live=activeCard(index);
    auto& c=cards[live];
    auto& slot=state.slot(live);
    if(c.edit)c.finishEntry(true,false);
    if(c.held)c.closeGesture(false);
    const auto prior=state.capture(L"");
    slot.visible=!slot.visible;
    refreshAll(false);
    if(slot.visible&&!resolveOverlaps(true)){
        state.apply(prior);
        refreshAll(false);
        if(editing)library.message(L"桌面空间不足，请先缩小组件");
        else warn(L"没有足够的桌面空间，请先缩小组件。");
        notifyPreferences();return;
    }
    if(slot.visible&&raised&&c.monitor!=fullscreen)
        SetWindowPos(c.hwnd,owner,0,0,0,0,stackFlags|SWP_SHOWWINDOW);
    save();
}

bool App::cycleStack(int index,int direction){
    int g=state.stackOf(index);
    if(g<0)return false;
    const auto& stack=state.stacks[g];
    const int count=int(stack.members.size());
    turnStack(g,(stack.active+direction+count)%count,direction,true);
    return true;
}
void App::turnStack(int group,int page,int direction,bool manual){
    if(locked||modal||!validGroup(state,group))return;
    auto& stack=state.stacks[group];
    if(page<0||page>=int(stack.members.size())||stack.active==page)return;
    auto& from=cards[stack.members[stack.active]];
    auto& to=cards[stack.members[page]];
    if(from.held||from.edit||from.dragged||to.held||from.monitor==fullscreen)return;
    const bool visible=state.slot(from.index).visible;
    const auto now=GetTickCount64();
    if(manual)timing(*this,stack).manual(now);
    if(from.retiring){ShowWindow(from.retiring,SW_HIDE);from.retiring=nullptr;}
    from.previousPage.reset();
    from.view.hovered=from.view.pressed=from.view.focus=None;
    if(!reduced&&!contrast&&visible){
        to.previousPage=std::make_unique<View>(from.view);
        to.slideStarted=0;
        to.slideDirection=direction;
    }else to.previousPage.reset();
    // Flipping a page is not a placement gesture. Automatic groups keep
    // their shared default cell through page changes and display switches.
    state.slot(to.index)=state.slot(from.index);
    state.slot(from.index).visible=false;
    stack.active=page;
    to.locate(from.monitor);
    to.moveTo(from.pos);
    to.pose=from.pose;to.depth=from.depth;
    // Retain the real one-minute chart during a short peek at the battery.
    // A long stay, occlusion or leaving the desktop still suspends counters.
    if(visible&&from.view.kind==Kind::System)to.keepLoadUntil=now+10000;
    to.keyMode=from.keyMode;from.keyMode=false;
    to.returnFocus=std::exchange(from.returnFocus,nullptr);
    to.over=std::exchange(from.over,false);
    to.wheel=std::exchange(from.wheel,0);
    to.view.hovered=to.view.pressed=to.view.focus=None;
    to.dirty=true;
    if(visible){
        // Keep the old front buffer in place until the new page presents.
        // Only one window participates in sampling, hit handling and drawing.
        SetWindowPos(to.hwnd,from.hwnd,0,0,0,0,stackFlags|SWP_SHOWWINDOW);
        to.retiring=from.hwnd;
        if(to.over){
            TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,to.hwnd,0};
            TrackMouseEvent(&track);
        }
        if(to.keyMode)to.command(Focus);
    }
    if(to.view.kind==Kind::Weather){from.weather.sync(*this);to.weather.sync(*this);}
    clock();ambient(true);save();
}

void App::scheduleStacks(){
    if(!awake||locked||state.stacks.empty())return;
    SetTimer(root(),smartTimer,40,nullptr);
}
void App::smartStacks(){
    KillTimer(root(),smartTimer);
    if(!awake||locked||state.stacks.empty())return;
    const auto now=GetTickCount64();
    ULONGLONG next=0;
    auto wake=[&](ULONGLONG when){if(!next||when<next)next=when;};
    SYSTEMTIME today{};GetLocalTime(&today);
    SYSTEM_POWER_STATUS power{};
    bool checked=false,hasPower=false;
    for(int g=0;g<int(state.stacks.size());++g){
        const auto& group=state.stacks[g];
        if(!group.automatic)continue;
        auto& c=cards[group.members[group.active]];
        if(!state.slot(c.index).visible||c.monitor==fullscreen)continue;
        auto& rule=timing(*this,group);
        Kind wanted;
        if(c.view.kind==Kind::System||c.view.kind==Kind::Battery){
            if(!checked){checked=true;hasPower=GetSystemPowerStatus(&power)!=FALSE;}
            wake(now+30000);
            if(!hasPower||power.BatteryFlag==255)continue;
            wanted=rule.device(now,power.ACLineStatus,power.BatteryLifePercent,(power.BatteryFlag&128)==0);
            if(rule.plugUntil>now)wake(rule.plugUntil);
        }else if(c.view.kind==Kind::Calendar||c.view.kind==Kind::Tasks){
            wanted=agendaPage(state,today);
            // The next local midnight also matters when the clock is hidden.
            wake(now+1000ULL*(86400-3600*today.wHour-60*today.wMinute-today.wSecond));
        }else continue;
        if(rule.holdUntil>now){wake(rule.holdUntil);continue;}
        if(c.view.kind==wanted)continue;
        if(modal||c.held||c.edit||c.keyMode||
           (!c.view.effects.empty()&&now-c.view.effects.back().start<700)){
            wake(now+1000);continue;
        }
        const int page=1-group.active;
        if(wanted==Kind::Calendar)cards[group.members[page]].view.monthDelta=0;
        turnStack(g,page,page?1:-1,false);
    }
    if(next)SetTimer(root(),smartTimer,UINT(std::max<ULONGLONG>(40,next-now)),nullptr);
}
} // namespace widgets

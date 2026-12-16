#include "App.h"
#include "FixedStacks.h"

namespace widgets {
namespace {
bool validGroup(const State& s,int group){
    return group>=0&&group<int(s.stacks.size());
}
StackTiming& timing(App& app,const Stack& group){
    return app.cards[group.members.front()].timing;
}
// Changing membership is immediate. A pending page animation must not
// keep an old window on screen or replay it on the next manual turn.
void endTransition(App& app,const Stack& stack){
    for(int i:stack.members){
        auto& c=app.cards[i];
        if(c.edit)c.finishEntry(true,false);
        if(c.held)c.closeGesture(false);
        c.previousPage.reset();
        c.retiring=nullptr;
        c.reveal.reset();
        c.wheel=0;
        c.view.timerDraft=-1;
        c.keepLoadUntil=0;
        c.view.hovered=c.view.pressed=c.view.focus=None;
        c.dirty=true;
    }
    timing(app,stack)={};
}
void selectPage(App& app,Stack& stack,int page){
    auto& previous=app.state.slot(stack.members[stack.active]);
    app.state.slot(stack.members[page])=previous;
    previous.visible=false;
    stack.active=page;
}
}

int App::activeCard(int index)const{
    const int g=state.groupOf(index);
    if(g<0)return index;
    const auto& group=state.stacks[g];
    return group.members[group.active];
}
bool App::shown(int index)const{
    return index>=0&&index<int(cards.size())&&state.slot(activeCard(index)).visible;
}
PCWSTR App::displayTitle(int index,PCWSTR title)const{
    if(state.stacked(index)||state.groupOf(index)<0)return title;
    if(index==1)return activeCard(index)==1?L"日历":L"提醒事项";
    if(index==5)return activeCard(index)==5?L"系统状态":L"电池";
    return title;
}
bool App::displayDigital()const{return state.digitalAt(activeCard(0));}

void App::syncStacks(){
    for(const auto& group:state.stacks){
        const int live=group.members[group.active];
        if(!group.included(group.active))state.slot(live).visible=false;
        for(int i:group.members)if(i!=live){
            state.slot(i)=state.slot(live);
            state.slot(i).visible=false;
        }
    }
}
void App::resizeStack(int index,bool large){
    const int g=state.groupOf(index);
    if(g<0)cards[index].wideFlag()=large;
    else for(int member:state.stacks[g].members)cards[member].wideFlag()=large;
}
void App::toggleGroup(int index,HWND owner,const Profile* history){
    if(!awake||locked||modal||index<0||index>=int(cards.size()))return;
    const int live=activeCard(index);
    auto& card=cards[live];
    if(card.edit)card.finishEntry(true,false);
    if(card.held)card.closeGesture(false);
    const auto prior=state.capture(L"");
    const bool show=!state.slot(live).visible;
    const int g=state.groupOf(index);
    // If the last page was removed, the general switch restores just it.
    if(show&&g>=0)state.stacks[g].removed&=~(1u<<state.stacks[g].active);
    state.slot(live).visible=show;
    refreshAll(false);
    if(show&&!resolveOverlaps(true)){
        state.apply(prior);
        refreshAll(false);
        if(editing)library.message(L"桌面空间不足，请先缩小组件");
        else warn(L"没有足够的桌面空间，请先缩小组件。");
        notifyPreferences();return;
    }
    if(show)card.appear();
    rememberLayout(history?*history:prior);
    if(show&&!state.desktopHidden&&raised&&card.monitor!=fullscreen)
        SetWindowPos(card.hwnd,owner,0,0,0,0,stackFlags|SWP_SHOWWINDOW);
    save();
}

void App::hideCard(int index){
    if(!awake||locked||modal||!state.slot(index).visible)return;
    const int g=state.groupOf(index);
    if(g<0){toggleGroup(index);return;}
    auto& group=state.stacks[g];
    endTransition(*this,group);
    rememberLayout(state.capture(L""));
    group.removed|=1u<<group.active;
    if(group.pageCount())selectPage(*this,group,group.nextPage(1));
    else state.slot(index).visible=false;
    refreshAll(false);
    if(group.pageCount())cards[group.members[group.active]].appear(true);
    save();
}

void App::toggleStack(int index){
    const int g=state.groupOf(index);
    if(!awake||locked||modal||g<0)return;
    auto& group=state.stacks[g];
    endTransition(*this,group);
    rememberLayout(state.capture(L""));
    group.enabled=!group.enabled;
    refreshAll(false);
    save();
}

void App::selectClock(int page){
    const int g=state.groupOf(0);
    if(!awake||modal||locked||g<0||page<0||page>2)return;
    const auto prior=state.capture(L"");
    if(page==2&&!state.stacks[g].hasCountdown()){
        const int index=addCountdownPage(state);
        if(index<0)return;
        try{createCard(index,Kind::Clock);}
        catch(...){state.apply(prior);warn(L"无法创建倒计时。");return;}
    }
    auto& group=state.stacks[g];
    if(group.active!=page){
        endTransition(*this,group);
        selectPage(*this,group,page);
    }
    group.removed&=~(1u<<page);
    const int live=group.members[page];
    if(!state.slot(live).visible)toggleGroup(live,nullptr,&prior);
    else if(prior!=state.capture(L"")){
        rememberLayout(prior);
        refreshAll(false);save();
    }
}
bool App::cycleStack(int index,int direction,bool fromSettings){
    const int g=state.groupOf(index);
    if(g<0||!awake||modal||locked)return false;
    auto& stack=state.stacks[g];
    if(!fromSettings){
        if(!stack.enabled||stack.pageCount()<2)return false;
        turnStack(g,stack.nextPage(direction),direction,true);
        return true;
    }
    // Settings can explicitly choose a pinned page and restore a removed
    // one. Desktop gestures and automatic rules never change membership.
    const int count=int(stack.members.size());
    const int next=(stack.active+direction+count)%count;
    if(stack.enabled&&stack.included(next)){
        turnStack(g,next,direction,true);
        return true;
    }
    const auto prior=state.capture(L"");
    endTransition(*this,stack);
    const bool empty=stack.pageCount()==0;
    const int previous=stack.active;
    stack.removed&=~(1u<<next);
    selectPage(*this,stack,next);
    timing(*this,stack).manual(GetTickCount64());
    if(empty){
        const int live=stack.members[next];
        toggleGroup(live,nullptr,&prior);
        if(!state.slot(live).visible){
            // An overlap rollback can replace the entire stack vector.
            state.stacks[g].removed|=1u<<next;
            state.stacks[g].active=previous;
            library.refresh();notifyPreferences();
            return false;
        }
    }else{
        rememberLayout(prior);
        refreshAll(false);
        save();
    }
    return true;
}
void App::turnStack(int group,int page,int direction,bool manual){
    if(locked||modal||!validGroup(state,group))return;
    auto& stack=state.stacks[group];
    if(!stack.enabled)return;
    if(page<0||page>=int(stack.members.size())||stack.active==page||!stack.included(page))return;
    auto& from=cards[stack.members[stack.active]];
    auto& to=cards[stack.members[page]];
    if(from.held||from.edit||from.dragged||to.held||(fullscreen&&from.monitor==fullscreen))return;
    const bool visible=state.slot(from.index).visible&&!state.desktopHidden;
    const auto now=GetTickCount64();
    if(manual)timing(*this,stack).manual(now);
    if(from.retiring){ShowWindow(from.retiring,SW_HIDE);from.retiring=nullptr;}
    from.view.hovered=from.view.pressed=from.view.focus=None;
    if(!reduced&&!contrast&&visible){
        to.previousPage=std::move(from.previousPage);
        if(!to.previousPage)to.previousPage=std::make_unique<PageTurn>();
        to.previousPage->target(from.index,from.view,to.index,direction);
        to.slideStarted=0;
        to.slideDirection=direction;
    }else{to.previousPage.reset();from.previousPage.reset();}
    // Flipping a page is not a placement gesture. Automatic groups keep
    // their shared default cell through page changes and display switches.
    selectPage(*this,stack,page);
    to.locate(from.monitor);
    if(from.layout.temporary)to.layout=from.layout;
    to.moveTo(from.pos);
    to.pose=from.pose;to.depth=from.depth;
    to.reveal.reset();from.reveal.reset();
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
    if(!awake||locked||state.desktopHidden||state.stacks.empty())return;
    SetTimer(root(),smartTimer,40,nullptr);
}
void App::smartStacks(){
    KillTimer(root(),smartTimer);
    if(!awake||locked||state.desktopHidden||state.stacks.empty())return;
    const auto now=GetTickCount64();
    ULONGLONG next=0;
    auto wake=[&](ULONGLONG when){if(!next||when<next)next=when;};
    SYSTEMTIME today{};GetLocalTime(&today);
    SYSTEM_POWER_STATUS power{};
    bool checked=false,hasPower=false;
    for(int g=0;g<int(state.stacks.size());++g){
        const auto& group=state.stacks[g];
        if(!group.enabled||!group.automatic||group.pageCount()<2)continue;
        auto& c=cards[group.members[group.active]];
        if(!state.slot(c.index).visible||c.monitor==fullscreen)continue;
        auto& rule=timing(*this,group);
        Kind wanted;
        if(c.view.kind==Kind::System||c.view.kind==Kind::Battery){
            if(!checked){
                checked=true;
                hasPower=GetSystemPowerStatus(&power)!=FALSE;
                // The isolated probe can exercise the actual stack transitions
                // on desktops without a battery. Never alter machine power.
                if(test)if(auto value=INT_PTR(GetPropW(root(),L"TestDevicePower"))){
                    power.ACLineStatus=BYTE(value>>16);
                    power.BatteryFlag=BYTE(value>>8);
                    power.BatteryLifePercent=BYTE(value);
                    hasPower=true;
                }
            }
            wake(now+30000);
            if(!hasPower)continue;
            wanted=devicePage(power,c.view.kind);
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

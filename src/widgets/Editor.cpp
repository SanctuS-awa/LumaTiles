#include "App.h"
#include "DisplayLayout.h"
#include "../DesktopLayer.h"
#include <shellscalingapi.h>
#include <stdexcept>
#include <cwctype>

namespace widgets {
namespace {
std::wstring titleFor(int index,Kind kind){
    std::wstring name=names[int(kind)];
    if(index>=cardCount)name+=L"."+std::to_wstring(index);
    return name;
}
bool widthFor(Kind kind,bool large){
    return kind==Kind::Music || (kind!=Kind::Clock&&large);
}
void releaseCard(Card& c){
    releasePersonal(c);
    if(c.edit)c.finishEntry(true,false);
    c.closeGesture(false);
    c.gpu.reset();
    if(c.hwnd){
        SetWindowLongPtrW(c.hwnd,GWLP_USERDATA,0);
        DestroyWindow(c.hwnd);
        c.hwnd=nullptr;
    }
}
bool overWindow(HWND w,POINT p){
    RECT r{};
    return w&&IsWindowVisible(w)&&GetWindowRect(w,&r)&&PtInRect(&r,p);
}
}

bool& Card::digital(){
    return index<cardCount?app->state.digital:app->state.extras[index-cardCount].digital;
}
bool& Card::wideFlag(){
    return index<cardCount?app->state.doubleWidth[id]:app->state.extras[index-cardCount].wideCard;
}
const std::wstring& Card::city()const{
    return index<cardCount?app->state.city:app->state.extras[index-cardCount].city;
}
int Card::editAction(POINT local)const{
    if(!app->editing)return None;
    const float x=(local.x-layout.pad)/layout.scale,y=(local.y-layout.pad)/layout.scale;
    if((x-6)*(x-6)+(y-6)*(y-6)<=13*13)return HideCard;
    if(resizable(view.kind)&&std::abs(y-(side-3))<=13&&std::abs(x-((view.wideCard?wide:side)-19))<=23)
        return ChangeWidth;
    return None;
}

bool App::visibleKind(Kind kind)const{
    if(state.desktopHidden)return false;
    for(const auto& c:cards)if(c.view.kind==kind&&state.slot(c.index).visible)return true;
    return false;
}
void App::createCard(int index,Kind kind){
    const bool append=index==int(cards.size());
    if(append)cards.emplace_back();
    auto& c=cards.at(index);
    c.app=this;c.index=index;c.id=int(kind);c.view.kind=kind;c.weather.index=index;
    c.view.countdown=state.countdownAt(index);
    if(index>=cardCount)c.weather.deferRefresh=weather.deferRefresh;
    try{
        const auto title=titleFor(index,kind);
        if(!CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,
            windowClass,title.c_str(),WS_POPUP,0,0,100,100,nullptr,nullptr,GetModuleHandleW(nullptr),&c))
            throw std::runtime_error("Card creation failed");
        if(personalKind(kind))setupPersonal(c);
        if(awake){
            if(!cards.front().gpu)throw std::runtime_error("Graphics unavailable");
            c.gpu=std::make_unique<luma::Renderer>(c.hwnd,false,cards.front().gpu.get());
            if(kind==Kind::Weather)c.weather.start(*this);
        }
    }catch(...){
        releaseCard(c);
        if(append)cards.pop_back();
        throw;
    }
}
void App::beginEditing(){
    if(awake&&!locked&&!modal&&!fullscreen)PostMessageW(dock,WM_COMMAND,EditDesktop,0);
}
void App::editInPlace(HWND parent){
    if(!awake||locked||modal||fullscreen)return;
    editorHost=parent;
    if(editing)return;
    editing=true;
    if(raised){
        raised=false;
        const HWND after=luma::desktop::anchor();
        for(auto& c:cards)if(state.slot(c.index).visible)SetWindowPos(c.hwnd,after,0,0,0,0,stackFlags);
        ambient(true);
    }
    for(auto& c:cards){
        if(c.held)c.closeGesture(false);
        if(c.edit)c.finishEntry(true,false);
        c.view.hovered=c.view.pressed=c.view.focus=None;
        c.keyMode=c.over=false;c.dirty=true;
    }
}
void App::embedEditor(HWND parent,RECT bounds,int dpi,bool profiles){
    editInPlace(parent);
    if(!editing)return;
    library.open(*this,parent,bounds,dpi,profiles);
    if(!library.hwnd){
        editing=false;
        warn(L"无法打开智能叠放设置。");
    }
}
void App::endEditing(bool notify,bool keepPanel){
    editorHost=nullptr;
    if(!editing){if(!keepPanel&&library.hwnd)library.close();return;}
    for(auto& c:cards){
        if(c.held)c.closeGesture(false);
        c.view.hovered=c.view.pressed=None;
        c.over=false;c.dirty=true;
    }
    editing=false;
    grid.hide();
    if(!keepPanel)library.close();
    if(notify&&leaveEditor)leaveEditor();
}

bool App::resolveOverlaps(bool persist){
    // If the user changed a size while this display was already adapting,
    // validate the change without committing the temporary arrangement.
    std::array<bool,maxCards> priorFallback{};
    if(persist)for(const auto& c:cards)priorFallback[c.index]=c.layout.wasTemporary;
    // A cancelled drag or an explicit size/profile change must start from
    // requested dimensions, even after a successful temporary fit.
    if(std::any_of(cards.begin(),cards.end(),[](const Card& c){return c.layout.temporary;})){
        for(auto& c:cards)if(state.slot(c.index).placed)c.place();
        for(auto& c:cards)if(!state.slot(c.index).placed)c.place();
    }
    std::map<HMONITOR,std::vector<GridItem>> screens;
    for(auto& c:cards)if(c.monitor&&state.slot(c.index).visible)
        screens[c.monitor].push_back({c.index,c.layout.rect(c.pos)});
    RECT bar{};
    if(IsWindowVisible(dock))GetWindowRect(dock,&bar);
    bool complete=true;
    for(auto& [_,items]:screens){
        const auto device=cards[items.front().index].info.szDevice;
        if(!persist||std::any_of(items.begin(),items.end(),[&](const GridItem& item){
            return priorFallback[item.index]||display::borrowed(state.slot(item.index),device);
        })){
            std::vector<display::Placement> positions;
            for(const auto& item:items){
                auto& c=cards[item.index];
                positions.push_back({item.index,c.layout,c.pos});
            }
            if(!display::fit(positions,state,device,bar,!persist)){
                complete=false;
                continue;
            }
            for(const auto& p:positions)if(p.layout.temporary){
                auto& c=cards[p.index];
                c.layout=p.layout;
                c.pose.scale=c.layout.scale;
                c.pose.x=c.layout.width()*.5f;
                c.pose.y=c.layout.height()*.5f;
                c.moveTo(p.pos);
            }
            continue;
        }
        int anchor=-1;
        RECT intersection{};
        for(const auto& item:items){
            if(IntersectRect(&intersection,&item.rect,&bar))anchor=item.index;
            for(const auto& other:items)
                if(item.index<other.index&&IntersectRect(&intersection,&item.rect,&other.rect))anchor=item.index;
        }
        if(anchor<0)continue;
        auto& c=cards[anchor];
        std::erase_if(items,[&](const auto& item){return item.index==anchor;});
        auto plan=planGrid(c.layout,c.pos,items,bar);
        if(!plan.valid){
            for(auto cell:plan.cells){
                auto attempt=planGrid(c.layout,{cell.right-c.layout.w,cell.top},items,bar);
                if(attempt.valid){plan=std::move(attempt);break;}
            }
        }
        if(!plan.valid)return false;
        plan.moves.push_back({anchor,plan.target});
        for(const auto& move:plan.moves){
            auto& target=cards[move.index];
            target.moveTo({move.rect.left,move.rect.top});
            target.layout.remember(target.pos,state.slot(move.index),target.info.szDevice);
        }
    }
    return complete;
}

App::Placement App::placement(Kind kind,bool large,POINT screen,int moving){
    Placement dest;
    dest.monitor=MonitorFromPoint(screen,MONITOR_DEFAULTTONEAREST);
    auto& mi=dest.info;
    mi.cbSize=sizeof(mi);
    if(!GetMonitorInfoW(dest.monitor,&mi)||dest.monitor==fullscreen)return dest;
    UINT dpi=96,dy=96;
    GetDpiForMonitor(dest.monitor,MDT_EFFECTIVE_DPI,&dpi,&dy);
    auto& l=dest.layout;
    auto widths=state.doubleWidth;
    if(moving<cardCount)
        widths[int(kind)]=widthFor(kind,large);
    const int g=state.groupOf(moving);
    if(g>=0)for(int i:state.stacks[g].members)if(i<cardCount)widths[i]=large;
    const bool musicVisible=kind==Kind::Music||state.slots[int(Kind::Music)].visible;
    l=measure(mi.rcWork,dpi,state.zoom,int(kind),musicVisible,widths);
    l.w=px(l.scale*(widthFor(kind,large)?wide:side));
    for(const auto& c:cards)if(c.monitor==dest.monitor&&c.layout.temporary&&state.slot(c.index).visible)
        l=l.scaledTo(std::min(l.scale,c.layout.scale));
    std::vector<GridItem> others;
    for(auto& c:cards){
        if(c.index==moving||!state.slot(c.index).visible||c.monitor!=dest.monitor)continue;
        auto proposed=measure(mi.rcWork,dpi,state.zoom,c.id,musicVisible,widths);
        proposed.w=px(proposed.scale*(c.wideFlag()?wide:side));
        proposed=proposed.scaledTo(l.scale);
        Slot slot=state.slot(c.index);
        if(!slot.placed||c.layout.temporary)c.layout.remember(c.pos,slot,c.info.szDevice);
        others.push_back({c.index,proposed.rect(proposed.position(c.id,slot))});
    }
    RECT bar{};
    if(IsWindowVisible(dock))GetWindowRect(dock,&bar);
    const auto& c=cards[moving];
    POINT pos{};
    if(c.held||c.dragged)pos={screen.x-px(c.gripX*l.scale),screen.y-px(c.gripY*l.scale)};
    else pos={c.pos.x+(c.pos.x+c.layout.w/2>(l.work.left+l.work.right)/2?c.layout.w-l.w:0),c.pos.y};
    dest.plan=planGrid(l,pos,others,bar);
    return dest;
}
void App::commitPlacement(int index,const Placement& dest){
    const auto& plan=dest.plan;
    // Preserve existing auto-placed cards at their visible coordinates so
    // the following layout pass cannot undo a user's explicit arrangement.
    for(auto& c:cards){
        auto& s=state.slot(c.index);
        if(c.index!=index&&s.visible&&!s.placed&&c.monitor==dest.monitor&&!c.layout.temporary)
            c.layout.remember(c.pos,s,c.info.szDevice);
    }
    for(const auto& move:plan.moves){
        auto& c=cards[move.index];
        if(c.layout.preserveAnchor(state.slot(move.index),dest.info.szDevice))continue;
        auto resized=dest.layout;
        resized.w=px(resized.scale*(c.wideFlag()?wide:side));
        resized.remember({move.rect.left,move.rect.top},state.slot(move.index),dest.info.szDevice);
    }
    auto& slot=state.slot(index);slot.visible=true;
    dest.layout.remember({plan.target.left,plan.target.top},slot,dest.info.szDevice);
    refreshAll(false);
    save();
}
void App::previewMove(Card& c,POINT screen,bool commit){
    auto dest=placement(c.view.kind,c.view.wideCard,screen,c.index);
    if(!PtInRect(&dest.layout.work,screen)||overWindow(editorHost,screen))dest.plan.valid=false;
    if(commit){
        grid.hide();
        if(dest.plan.valid){rememberLayout(state.capture(L""));commitPlacement(c.index,dest);}
        else {c.place();resolveOverlaps(false);library.message(L"请拖到桌面的空位或其他卡片上");}
        return;
    }
    if(dest.monitor&&dest.monitor!=c.monitor)c.locate(dest.monitor);
    const POINT at=c.layout.limit({screen.x-px(c.gripX*c.layout.scale),screen.y-px(c.gripY*c.layout.scale)});
    if(at.x!=c.pos.x||at.y!=c.pos.y)c.moveTo(at);
    grid.show(dest.plan,dest.layout);
}
void App::cancelDrag(){grid.hide();}
void App::resizeWidget(int index){
    if(modal||locked||index<0||index>=int(cards.size()))return;
    auto& c=cards[index];
    if(!resizable(c.view.kind)||!state.slot(index).visible)return;
    bool large=!c.wideFlag();
    // A resize badge changes the card's width, not its owning monitor.
    if(c.layout.preserveAnchor(state.slot(index),c.info.szDevice)){
        setWide(c.view.kind,large);
        return;
    }
    auto dest=placement(c.view.kind,large,{c.pos.x+c.layout.w/2,c.pos.y+c.layout.h/2},index);
    if(!dest.plan.valid){
        if(editing)library.message(L"空间不足，请先移动卡片");
        else warn(L"空间不足，请先移动卡片");
        return;
    }
    rememberLayout(state.capture(L""));
    resizeStack(index,large);
    c.view.hovered=None;
    commitPlacement(index,dest);
}
void App::flushEditorChanges(){
    auto batch=std::exchange(editorChanges,{});
    for(auto& change:batch)change();
}

bool App::saveProfile(std::wstring name){
    if(!editing||modal||locked)return false;
    auto blank=[](wchar_t ch){return iswspace(ch)||ch==0x3000;};
    while(!name.empty()&&blank(name.back()))name.pop_back();
    name.erase(name.begin(),std::find_if_not(name.begin(),name.end(),blank));
    if(name.empty()||name.size()>maxProfileName){library.message(L"请输入 1 至 24 个字的名称");return false;}
    if(std::any_of(state.profiles.begin(),state.profiles.end(),[&](const auto& p){return !_wcsicmp(p.name.c_str(),name.c_str());})){
        library.message(L"名称已使用，请换个名称");return false;
    }
    if(state.profiles.size()>=maxProfiles){library.message(L"最多保存 12 套布局");return false;}
    state.profiles.push_back(state.capture(name));
    if(!saveState(folder,state)){state.profiles.pop_back();library.message(L"无法保存，请检查存储空间");return false;}
    library.refresh();
    library.message(L"布局已保存");
    return true;
}
void App::applyProfile(int index){
    if(!editing||modal||locked||index<0||index>=int(state.profiles.size()))return;
    editorChanges.emplace_back([this,profile=state.profiles[index]]{
        if(!modal&&!locked)restoreProfile(profile);
    });
    PostMessageW(root(),WM_NULL,0,0);
}
void App::rememberLayout(Profile prior){
    if(undoLayouts.size()==12)undoLayouts.pop_front();
    undoLayouts.push_back(std::move(prior));
}
void App::undoLayout(){
    if(!awake||modal||locked||undoLayouts.empty())return;
    // Rebuild native windows outside the current message or render callback.
    editorChanges.emplace_back([this]{
        if(!modal&&!locked&&!undoLayouts.empty())restoreProfile(undoLayouts.back(),true);
    });
    PostMessageW(root(),WM_NULL,0,0);
}
void App::restoreProfile(const Profile& profile,bool undo){
    for(auto& c:cards){
        c.elastic.reset();
        if(c.edit)c.finishEntry(true,false);
        if(c.held)c.closeGesture(false);
    }
    grid.hide();
    const auto prior=state.capture(L"");
    auto load=[&](const Profile& p,bool validate){
        state.stacks.clear();
        for(auto& c:cards){c.retiring=nullptr;c.previousPage.reset();c.timing={};}
        while(cards.size()>cardCount){
            releaseCard(cards.back());
            cards.pop_back();
        }
        state.apply(p);
        KillTimer(cards[3].hwnd,forecastTimer);
        const bool defer=weather.deferRefresh;
        weather=WeatherController{};weather.deferRefresh=defer;
        cards[3].view.weather={};
        weather.start(*this);
        for(const auto& e:state.extras)createCard(int(cards.size()),e.kind);
        refreshAll(false);
        if(validate&&!resolveOverlaps(true))throw std::runtime_error("Layout does not fit this desktop");
    };
    try{load(profile,true);}
    catch(...){
        // The prior layout may itself require the temporary small-screen fit.
        try{load(prior,false);}catch(...){state.stacks.clear();state.extras.resize(cards.size()-cardCount);refreshAll(false);}
        if(editing)library.message(L"未能载入这套布局");
        return;
    }
    if(undo)undoLayouts.pop_back();
    else rememberLayout(prior);
    for(auto& group:state.stacks)
        cards[group.members.front()].timing.manual(GetTickCount64());
    save();
    if(editing)library.message(undo?L"已撤销上一步":L"已应用布局");
}
void App::deleteProfile(int index){
    if(!editing||modal||locked||index<0||index>=int(state.profiles.size()))return;
    auto prior=state.profiles[index];
    state.profiles.erase(state.profiles.begin()+index);
    if(!saveState(folder,state)){
        state.profiles.insert(state.profiles.begin()+index,std::move(prior));
        library.message(L"未能删除布局");return;
    }
    library.refresh();
    library.message(L"已删除布局");
}
} // namespace widgets

#pragma once
#include "Widgets.h"
#include <algorithm>
#include <tuple>
#include <utility>

namespace widgets {
// Append on demand so a profile made before countdowns keeps its original
// clock pair, city indices and selected page. The caller chooses when to
// switch to the new page or explicitly restore a removed one.
inline int addCountdownPage(State& state){
    const int id=state.groupOf(0);
    if(id<0)return -1;
    auto& clocks=state.stacks[id];
    if(clocks.hasCountdown())return clocks.members[2];
    const int timer=cardCount+int(state.extras.size());
    if(timer>=maxCards||clocks.members.size()!=2||clocks.members[0]!=0||
       clocks.members[1]!=7||clocks.active<0||clocks.active>1||
       !acceptsStack(state,clocks.members))return -1;
    Slot slot=state.slot(clocks.members[clocks.active]);
    slot.visible=false;
    const bool empty=clocks.pageCount()==0;
    state.extras.push_back({Kind::Clock,slot});
    clocks.members.push_back(timer);
    if(!clocks.separated.empty())clocks.separated.push_back(slot);
    if(empty)clocks.removed|=1u<<2;
    return timer;
}

namespace fixed_stacks {

// Earlier layouts could have one primary weather card and fifteen extra
// cities. Reserve the other eight slots for three pairs, music and a timer.
inline constexpr int maxCities=16;
static_assert(maxCards>=8+maxCities+3);

inline bool sameName(const std::wstring& a,const std::wstring& b){
    return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_EQUAL;
}

// Before fixed groups two different locations could legitimately share a
// display name. Keep their coordinates and give each a distinct v8 label.
inline std::wstring cityLabel(const State& result,const std::vector<int>& pages,const std::wstring& name){
    if(name.empty())return {};
    auto label=name;
    for(int n=2;std::any_of(pages.begin(),pages.end(),[&](int i){
        return sameName(result.cityAt(i),label);
    });++n){
        const auto suffix=L" ("+std::to_wstring(n)+L")";
        label=name.substr(0,48-suffix.size());
        if(!label.empty()&&IS_HIGH_SURROGATE(label.back()))label.pop_back();
        label+=suffix;
    }
    return label;
}

inline Profile normalize(const State& old,const std::wstring& name){
    State result;
    result.zoom=old.zoom;
    result.locked=old.locked;
    result.extras={{Kind::System},{Kind::Battery},{Kind::Clock}};
    result.extras[2].digital=true;
    const int count=cardCount+int(old.extras.size());

    // An existing stack keeps its selected page even when the entire group
    // is hidden. For independent copies prefer an explicitly placed card.
    auto rank=[&](int i){
        const int g=old.groupOf(i);
        bool selected=false;
        if(g>=0){
            const auto& stack=old.stacks[g];
            selected=stack.active>=0&&stack.active<int(stack.members.size())&&stack.members[stack.active]==i;
        }
        const auto& slot=old.slot(i);
        return std::tuple(slot.visible,selected,slot.placed,
                          old.kindAt(i)==Kind::Weather&&!old.cityAt(i).empty(),i<cardCount);
    };
    auto choose=[&](Kind a,Kind b){
        int best=-1;
        for(int i=0;i<count;++i){
            if(old.kindAt(i)!=a&&old.kindAt(i)!=b)continue;
            if(best<0||rank(i)>rank(best))best=i;
        }
        return best;
    };
    auto group=[&](std::vector<int> pages,int selected,int anchor,bool automatic,bool large){
        const Slot shared=anchor<0?Slot{false}:old.slot(anchor);
        for(int i:pages){
            if(i<cardCount)result.doubleWidth[i]=large;
            else result.extras[i-cardCount].wideCard=large;
            result.slot(i)=shared;
            result.slot(i).visible=shared.visible&&i==pages[selected];
        }
        result.stacks.push_back({std::move(pages),selected,automatic});
        // The selected visible page wins even for v9 layouts with multiple
        // visible windows. All other members share its position, hidden.
        auto& created=result.stacks.back();
        const int prior=old.groupOf(created.members.front());
        if(prior<0)return;
        const auto& previous=old.stacks[prior];
        if(previous.members!=created.members)return;
        for(int i:created.members)if(old.kindAt(i)!=result.kindAt(i))return;
        created.enabled=previous.enabled;
        created.separated=previous.separated;
        created.removed=previous.removed;
    };

    const int weather=choose(Kind::Weather,Kind::Weather);
    auto latitude=[&](int i){return i==3?old.latitude:old.extras[i-cardCount].latitude;};
    auto longitude=[&](int i){return i==3?old.longitude:old.extras[i-cardCount].longitude;};
    std::vector<int> sources,pages;
    int selected=0;
    for(int i=3;i<count;++i){
        if(old.kindAt(i)!=Kind::Weather)continue;
        const auto& city=old.cityAt(i);
        // Preserve the page index of a cleared city, including a selected
        // empty page. Discard only redundant independent placeholders.
        if(city.empty()&&i!=weather&&old.groupOf(i)<0&&i!=3)continue;
        auto duplicate=std::find_if(sources.begin(),sources.end(),[&](int j){
            return !city.empty()&&sameName(city,old.cityAt(j))&&
                   latitude(i)==latitude(j)&&longitude(i)==longitude(j);
        });
        if(duplicate!=sources.end()){
            if(i==weather)selected=int(duplicate-sources.begin());
            continue;
        }
        if(pages.size()>=maxCities)break;
        if(i==weather)selected=int(pages.size());
        const auto label=cityLabel(result,pages,city);
        if(pages.empty()){
            result.city=label;
            result.latitude=latitude(i);
            result.longitude=longitude(i);
            pages.push_back(3);
        }else{
            pages.push_back(cardCount+int(result.extras.size()));
            result.extras.push_back({Kind::Weather,{},false,false,label,latitude(i),longitude(i)});
        }
        sources.push_back(i);
    }
    if(pages.size()==1){
        result.extras.push_back({Kind::Weather});
        pages.push_back(8);
    }
    // Construct clock members only after the variable city count is known.
    const int clock=choose(Kind::Clock,Kind::Clock);
    const int priorClock=old.groupOf(0);
    std::vector<int> clocks{0,7};
    // These append-only slots can be interleaved. Keep their original order
    // so an older timer's removed mask and selection survive every restart.
    const int timer=priorClock>=0&&old.stacks[priorClock].hasCountdown()?
        old.stacks[priorClock].members[2]:-1;
    for(int i=cardCount;i<count;++i){
        if(i==timer){
            clocks.push_back(cardCount+int(result.extras.size()));
            result.extras.push_back({Kind::Clock});
        }else if(personalKind(old.kindAt(i))&&result.indexOf(old.kindAt(i))<0)
            result.extras.push_back(old.extras[i-cardCount]);
    }
    group(std::move(clocks),old.countdownAt(clock)?2:int(old.digitalAt(clock)),clock,false,false);
    const int agenda=choose(Kind::Calendar,Kind::Tasks);
    const bool fresh=agenda==1&&old.groupOf(1)<0&&!old.slot(1).placed&&
                     !old.slot(2).placed&&old.slot(2).visible;
    group({1,2},int(old.kindAt(agenda)==Kind::Tasks),agenda,true,
          old.wideAt(agenda)||(fresh&&old.wideAt(2)));
    result.slot(4)=old.slot(choose(Kind::Music,Kind::Music));
    group(std::move(pages),selected,weather,false,old.wideAt(weather));
    const int device=choose(Kind::System,Kind::Battery);
    group({5,6},int(device>=0&&old.kindAt(device)==Kind::Battery),device,true,
          device>=0&&old.wideAt(device));
    return result.capture(name);
}
} // namespace fixed_stacks

// Apply only layout fields so the shared reminders, dates, appearance and
// media permissions never move between layouts during the upgrade.
inline void useFixedStacks(State& state){
    state.apply(fixed_stacks::normalize(state,L""));
    for(auto& profile:state.profiles){
        State layout;
        layout.apply(profile);
        profile=fixed_stacks::normalize(layout,profile.name);
    }
}
} // namespace widgets

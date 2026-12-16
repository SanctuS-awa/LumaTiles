#pragma once
#include "Layout.h"

namespace widgets::display {
struct Placement {
    int index;
    Layout layout;
    POINT pos;
};

// One monitor, one common scale. Keep local anchors first, then cards visiting
// from disconnected displays, then automatic cells. In each class reserve all
// the clear anchors before relocating collisions to their nearest free edge.
// Never write back into State, even if the visitor stays through a reboot.
inline bool fit(std::vector<Placement>& cards,const State& state,std::wstring_view device,
                RECT dock,bool allowShrink=true){
    if(cards.empty())return true;
    if(cards.size()>maxCards||IsRectEmpty(&cards.front().layout.work))return false;
    for(const auto& card:cards)if(card.index<0||card.index>=maxCards)return false;
    auto priority=[&](int id){
        const auto& slot=state.slot(id);
        return slot.placed?int(borrowed(slot,device)):2;
    };
    auto order=[&](int id){
        const int group=state.groupOf(id);
        return group<0?id:state.stacks[group].members.front();
    };
    auto trial=cards;
    std::sort(trial.begin(),trial.end(),[&](const Placement& a,const Placement& b){
        return order(a.index)<order(b.index);
    });
    const auto requested=trial;
    const float scale=requested.front().layout.scale;
    for(int step=20;step>0;--step){
        trial=requested;
        const float current=step==20?scale:std::max(.2f,scale*(step*.05f));
        if(step!=20)for(auto& card:trial){
            auto& l=card.layout;
            l=l.scaledTo(current);
            l.temporary=true;
            const auto& slot=state.slot(card.index);
            card.pos=slot.placed||state.stacks.empty()?l.position(int(state.kindAt(card.index)),slot)
                                                    :l.fixedPosition(card.index,state);
        }
        std::array<RECT,maxCards> occupied{};
        auto reserve=[&](const Placement& card){
            RECT body=card.layout.rect(card.pos),hit{};
            if(!IntersectRect(&hit,&body,&card.layout.work)||!EqualRect(&hit,&body)
               ||IntersectRect(&hit,&body,&dock))return false;
            for(const auto& r:occupied)if(IntersectRect(&hit,&body,&r))return false;
            occupied[card.index]=body;
            return true;
        };
        bool valid=true;
        for(int rank=0;rank<3&&valid;++rank){
            for(const auto& card:trial)if(priority(card.index)==rank)reserve(card);
            for(auto& card:trial){
                if(priority(card.index)!=rank||!IsRectEmpty(&occupied[card.index]))continue;
                auto& l=card.layout;
                card.pos=l.available(l.limit(card.pos),occupied,dock);
                l.temporary=true;
                if(!reserve(card)){valid=false;break;}
            }
        }
        if(valid){cards.swap(trial);return true;}
        if(!allowShrink||current<=.2f)break;
    }
    return false;
}
} // namespace widgets::display

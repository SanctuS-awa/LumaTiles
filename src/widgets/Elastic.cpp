#include "App.h"

namespace widgets {
void releaseElastic(Card& card,bool cancel){
    auto stop=[&](Card& c){
        if(cancel)c.elastic.reset();
        else c.elastic.release();
        c.dirty=true;
    };
    stop(card);
    for(auto& c:card.app->cards)if(c.elastic.partner==card.hwnd)stop(c);
}

void updateElastic(Card& card,POINT screen){
    App& app=*card.app;
    if(!card.held||!card.dragged)return;
    if((app.state.locked&&!app.editing)||app.reduced||app.contrast||app.opaque||
       app.locked||!app.awake||card.monitor==app.fullscreen){
        releaseElastic(card,true);
        return;
    }
    auto& motion=card.elastic;
    const auto now=duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
    // Never carry an edge or a velocity sample into another DPI space.
    if(motion.display&&motion.display!=card.monitor){
        releaseElastic(card,true);
        motion.previous=screen;
        motion.sampleTime=now;
    }
    motion.display=card.monitor;
    motion.impulse(screen,card.grab,card.layout.scale,now);
    const RECT body=card.layout.rect(card.pos);
    Card* peer=nullptr;
    JointPair best{};
    for(auto& c:app.cards){
        if(&c==&card||c.monitor!=card.monitor||!app.state.slot(c.index).visible||
           !IsWindowVisible(c.hwnd))continue;
        const bool paired=c.hwnd==motion.partner&&c.elastic.partner==card.hwnd;
        const auto candidate=planJoin(body,c.layout.rect(c.pos),paired?&motion.neck:nullptr);
        if(candidate.score>best.score){best=candidate;peer=&c;}
    }
    for(auto& c:app.cards)if(c.elastic.partner==card.hwnd && &c!=peer){
        c.elastic.release();
        c.dirty=true;
    }
    motion.link(best.own,peer?peer->hwnd:nullptr);
    // Layout snapping can leave the stationary card unchanged for many
    // pointer samples. Its own spring schedules frames until it settles.
    if(peer&&(peer->elastic.partner!=card.hwnd||peer->elastic.neck!=best.peer)){
        peer->elastic.link(best.peer,card.hwnd);
        peer->dirty=true;
    }
    card.dirty=true;
}
} // namespace widgets

#pragma once
#include "Widgets.h"
#include <cmath>
#include <algorithm>
#include <string_view>
namespace widgets {
inline constexpr int margin=26;
inline int px(float v){return int(std::lround(v));}
namespace display {
inline bool borrowed(const Slot& slot,std::wstring_view device){
    return slot.placed&&!slot.monitor.empty()&&slot.monitor!=device;
}
}
struct Layout {
    RECT work{};
    float scale=1;
    int w=0,h=0,pad=0;
    bool wideCalendar=false,clockBeside=false,paired=false;
    bool temporary=false; // A display fallback, never part of the saved Slot.
    bool wasTemporary=false; // Before the most recent place() for a size change.
    bool preserveAnchor(const Slot& slot,std::wstring_view device) const {
        return temporary||display::borrowed(slot,device);
    }
    Layout scaledTo(float value) const {
        auto result=*this;
        result.scale=value;
        result.w=px(value*(w>h?wide:side));
        result.h=px(value*side);
        result.pad=px(value*margin);
        return result;
    }
    int width() const {return w+2*pad;}
    int height() const {return h+2*pad;}
    int xRange() const {return std::max(0,int(work.right-work.left)-w);}
    int yRange() const {return std::max(0,int(work.bottom-work.top)-h);}
    RECT rect(POINT top) const {return {top.x,top.y,top.x+w,top.y+h};}
    POINT limit(POINT pos) const {
        return {std::clamp(pos.x,work.left,work.left+xRange()),std::clamp(pos.y,work.top,work.top+yRange())};
    }
    // Pack unpinned groups in two columns. A switch of front page must
    // never cost another cell or alter the placement of any other group.
    POINT fixedPosition(int index,const State& state)const{
        const int inset=px(24*scale),pitch=px((side+gap)*scale);
        const int right=work.right-inset;
        int row=0,open=-1;
        POINT found{};
        auto place=[&](int id){
            if(!state.slot(id).visible||state.slot(id).placed)return false;
            const bool large=state.wideAt(id);
            int x=right-px((large?wide:side)*scale);
            int y;
            if(large)y=row++;
            else if(open<0)y=open=row++;
            else {y=open;open=-1;x-=pitch;}
            if(index!=id)return false;
            found=limit({x,work.top+inset+y*pitch});
            return true;
        };
        for(int id:{0,1,3,5,4}){
            if(id>=cardCount+int(state.extras.size()))continue;
            const int g=state.groupOf(id);
            if(g<0){
                if(place(id))return found;
            }else{
                const auto& group=state.stacks[g];
                if(place(group.members[group.active]))return found;
            }
        }
        for(int i=cardCount;i<cardCount+int(state.extras.size());++i)
            if(personalKind(state.kindAt(i))&&place(i))return found;
        return position(int(state.kindAt(index)),state.slot(index));
    }
    POINT position(int index,const Slot& slot) const {
        if(slot.placed) return limit({work.left+px(float(slot.x*xRange())),work.top+px(float(slot.y*yRange()))});
        int offset=px((side+gap)*scale);
        int inset=px(24*scale);
        // The calendar grows towards the left, keeping the right-hand grid
        // edge and the remaining rows aligned. Stack on narrow displays.
        int row=index<2?0:index-1,column=0;
        if(wideCalendar){
            if(clockBeside){
                if(index==int(Kind::Clock))column=-1;
            }else if(index==int(Kind::Clock))column=1;
            else ++row;
        }else if(index==int(Kind::Calendar))column=1;
        if(paired){
            if(index>=int(Kind::Weather))--row;
            if(index==int(Kind::Weather))column=1;
        }else if((index==int(Kind::Tasks)||index==int(Kind::Weather))&&w==h)column=1;
        // Allow for independent rounding of the four row positions.
        if(index==int(Kind::Music) && work.top+inset+row*offset+h>work.bottom-inset+2)
            return limit({work.right-inset-2*w-px(gap*scale),work.top+inset+(clockBeside?offset:0)});
        return limit({work.right-inset-px(wide*scale)+column*offset,work.top+inset+row*offset});
    }
    // Resolve collisions during auto-placement and explicit changes in size.
    // Do not move a previously pinned sibling to make space for a larger card.
    template<size_t N=cardCount>
    POINT available(POINT preferred,const std::array<RECT,N>& occupied,RECT dock) const {
        auto free=[&](POINT point,int spacing){
            RECT body=rect(point),overlap{};
            if(IntersectRect(&overlap,&body,&dock))return false;
            InflateRect(&body,spacing,spacing);
            for(const auto& r:occupied)if(IntersectRect(&overlap,&body,&r))return false;
            return true;
        };
        if(free(preferred,0))return preferred;
        // Any clear rectangle can slide until it meets an obstacle or the
        // work area. Test these edges rather than scanning screen pixels.
        for(int spacing:{px(gap*scale),0}){
            const int inset=spacing?px(24*scale):0;
            using Edges=std::array<LONG,3+2*(N+1)>;
            Edges xs{preferred.x,work.right-w-inset},ys{preferred.y,work.top+inset};
            int count=2;
            auto add=[&](const RECT& r,int pad){
                if(IsRectEmpty(&r))return;
                xs[count]=r.left-pad-w;ys[count++]=r.top-pad-h;
                xs[count]=r.right+pad;ys[count++]=r.bottom+pad;
            };
            for(const auto& r:occupied)add(r,spacing);
            add(dock,0);
            xs[count]=work.left+inset;ys[count++]=work.bottom-h-inset;
            POINT best{};
            long distance=LONG_MAX;
            for(int j=0;j<count;++j)for(int i=0;i<count;++i){
                auto p=limit({xs[i],ys[j]});
                auto d=std::abs(p.x-preferred.x)+std::abs(p.y-preferred.y);
                if(d<distance&&free(p,spacing)){distance=d;best=p;}
            }
            if(distance<LONG_MAX)return best;
        }
        return preferred;
    }
    void remember(POINT top,Slot& s,const wchar_t* display) const {
        auto p=limit(top);
        s.placed=true;s.monitor=display;
        s.x=double(p.x-work.left)/std::max(1,xRange());
        s.y=double(p.y-work.top)/std::max(1,yRange());
    }
    // Snap to working-area insets, align sibling edges or leave one grid gap.
    template<size_t N=cardCount>
    POINT snap(POINT p,const std::array<RECT,N>& others) const {
        int threshold=px(8*scale), pitch=px(gap*scale), inset=px(24*scale);
        auto best=[](LONG origin,LONG& current,LONG candidate,int thresholdPx){
            if(std::abs(origin-candidate)<thresholdPx) {current=candidate;return int(std::abs(origin-candidate));}
            return thresholdPx;
        };
        int tx=threshold,ty=threshold;
        POINT q=p;
        auto ax=[&](LONG x){tx=best(p.x,q.x,x,tx);};
        auto ay=[&](LONG y){ty=best(p.y,q.y,y,ty);};
        ax(work.left+inset);ax(work.right-w-inset);
        ay(work.top+inset);ay(work.bottom-h-inset);
        for(const RECT& r:others)if(!IsRectEmpty(&r)){
            ax(r.left);ax(r.right-w);ay(r.top);ay(r.bottom-h);
            if(p.y<=r.bottom+pitch && p.y+h>=r.top-pitch){ax(r.right+pitch);ax(r.left-w-pitch);}
            if(p.x<=r.right+pitch && p.x+w>=r.left-pitch){ay(r.bottom+pitch);ay(r.top-h-pitch);}
        }
        return limit(q);
    }
};
inline Layout measure(RECT w,unsigned dpi,int zoom,int index,bool musicVisible=true,
                      const std::array<bool,cardCount>& widths=defaultWidths){
    zoom=std::clamp(zoom,minZoom,maxZoom);
    const bool calendar=widths[int(Kind::Calendar)];
    const bool paired=!widths[int(Kind::Tasks)]&&!widths[int(Kind::Weather)];
    const bool large=index>=cardCount?index==int(Kind::System):
        index==int(Kind::Music)||(index!=int(Kind::Clock)&&widths[index]);
    float s=std::min({dpi/96.f*zoom*.01f,(w.right-w.left)/(wide+48.f),(w.bottom-w.top)/(3*side+2*gap+48.f)});
    // Prefer a clock beside the wide calendar, or above it in portrait.
    // Allow the music row to wrap to a second column on short displays.
    auto stack=[&](int rows){return (w.bottom-w.top)/(rows*side+(rows-1)*gap+48.f);};
    const int rows=3+int(musicVisible)-int(paired);
    const float columns=(w.right-w.left)/(2*wide+gap+48.f);
    const float beside=(w.right-w.left)/(wide+gap+side+48.f);
    float cap=std::max(columns,stack(rows));
    if(calendar)cap=std::max(std::min(cap,beside),stack(rows+1));
    s=std::min(s,cap);
    s=std::max(.2f,s);
    return {w,s,px(s*(large?wide:side)),px(s*side),px(s*margin),calendar,calendar&&s<=beside,paired};
}
inline Layout measure(RECT w,unsigned dpi,const State& state,Kind kind){
    return measure(w,dpi,state.zoom,int(kind),state.slots[int(Kind::Music)].visible,state.doubleWidth);
}
} // namespace widgets

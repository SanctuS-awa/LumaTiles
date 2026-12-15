#include "EditGrid.h"
#include <objidl.h>
#include <gdiplus.h>
#include <bit>
#include <cstdint>
#include <limits>

namespace widgets {
namespace {
bool overlap(const RECT& a,const RECT& b) {
    RECT unused{};
    return IntersectRect(&unused,&a,&b)!=FALSE;
}
bool contains(const RECT& outer,const RECT& r) {
    return r.left>=outer.left && r.right<=outer.right &&
           r.top>=outer.top && r.bottom<=outer.bottom;
}
long long distance(const RECT& r,POINT p) {
    const long long dx=static_cast<long long>(p.x)-r.left;
    const long long dy=static_cast<long long>(p.y)-r.top;
    return dx*dx+dy*dy;
}
RECT anchored(const RECT& cell,LONG width,LONG height) {
    return {cell.right-width,cell.top,cell.right,cell.top+height};
}
bool twoCells(const RECT& r) {
    return r.right-r.left>3*(r.bottom-r.top)/2;
}

// For any set of cards allowed to move, free 1x1 cells and horizontally
// adjacent pairs determine whether it can fit. Pairs form disjoint row
// paths, so taking alternating edges gives the exact maximum pair count.
using Mask=std::uint32_t;
static_assert(maxCards<32);
constexpr Mask hard=Mask(1)<<31;
constexpr Mask bit(int i){return Mask(1)<<i;}
struct Occupancy {
    Mask single=0,pair=0;
};
struct Planner {
    const std::vector<GridItem>& others;
    const std::vector<RECT>& cells;
    std::vector<Occupancy> blockers;
    Mask required=0,doubles=0,all=0;
    Mask conflicts[maxCards]{};
    Planner(const std::vector<GridItem>& items,const GridPlan& plan,const Layout& moving,RECT dock)
        :others(items),cells(plan.cells) {
        LONG w1=moving.h,w2=px(wide*moving.scale),height=moving.h;
        for(int i=0;i<int(others.size());++i){
            const auto& r=others[i].rect;
            if(twoCells(r))doubles|=bit(i);
            auto& width=twoCells(r)?w2:w1;
            width=std::max(width,r.right-r.left);
            height=std::max(height,r.bottom-r.top);
            if(!contains(moving.work,r)||overlap(r,dock)||overlap(r,plan.target))required|=bit(i);
            for(int j=0;j<i;++j)if(overlap(r,others[j].rect))conflicts[i]|=bit(j);
            all|=bit(i);
        }
        auto blocked=[&](RECT r){
            if(!contains(moving.work,r)||overlap(r,plan.target)||overlap(r,dock))return hard;
            Mask mask=0;
            for(int i=0;i<int(others.size());++i)if(overlap(others[i].rect,r))mask|=bit(i);
            return mask;
        };
        blockers.reserve(cells.size());
        for(size_t i=0;i<cells.size();++i){
            const auto& cell=cells[i];
            const bool sameRow=i+1<cells.size()&&cell.top==cells[i+1].top;
            blockers.push_back({blocked(anchored(cell,w1,height)),
                                sameRow?blocked(anchored(cell,w2,height)):hard});
        }
        for(size_t i=1;i<blockers.size();++i)
            blockers[i-1].pair|=blockers[i-1].single|blockers[i].single;
    }
    bool fits(Mask moved)const {
        for(int i=0;i<int(others.size());++i)
            if(!(moved&bit(i))&&(conflicts[i]&~moved))return false;
        if(!moved)return true;
        int pairs=std::popcount(moved&doubles);
        int spaces=std::popcount(moved)+pairs;
        bool taken=false;
        for(const auto& b:blockers){
            if(!(b.single&~moved))--spaces;
            taken=!taken&&!(b.pair&~moved);
            if(taken)--pairs;
            if(spaces<=0&&pairs<=0)return true;
        }
        return false;
    }
    Mask choose()const {
        if(fits(required))return required;
        // Usually the intersecting cards can simply swap into a free slot.
        // For fragmented rows, try the nearest one and two neighbours first.
        std::vector<int> candidates;
        for(int i=0;i<int(others.size());++i)if(!(required&bit(i)))candidates.push_back(i);
        auto cost=[&](int i) {
            long long best=LLONG_MAX;
            const auto& r=others[i].rect;
            for(int j=0;j<int(others.size());++j)if(required&bit(j))
                best=std::min(best,distance(others[j].rect,{r.left,r.top}));
            return best;
        };
        std::stable_sort(candidates.begin(),candidates.end(),[&](int a,int b){return cost(a)<cost(b);});
        for(int a:candidates)if(fits(required|bit(a)))return required|bit(a);
        for(int a:candidates)for(int b:candidates)if(b>a&&fits(required|bit(a)|bit(b)))
            return required|bit(a)|bit(b);
        if(!fits(all))return hard;
        // Keep far-away cards pinned wherever possible, even on crowded
        // grids. Bound the work during mouse moves instead of permuting all
        // 20 cards when several rows have to be re-packed.
        Mask moved=all;
        for(auto it=candidates.rbegin();it!=candidates.rend();++it)
            if(fits(moved&~bit(*it)))moved&=~bit(*it);
        return moved;
    }
    bool place(Mask moved,std::vector<GridItem>& result) {
        if(moved==hard)return false;
        if(!moved)return true;
        auto occupy=[&](size_t pos,bool pair){
            blockers[pos].single=blockers[pos].pair=hard;
            if(pos)blockers[pos-1].pair=hard;
            if(pair)blockers[pos+1].single=blockers[pos+1].pair=hard;
        };
        auto enoughPairs=[&](size_t skip,int needed){
            if(!needed)return true;
            for(size_t j=0;j<blockers.size();++j){
                if(j+1>=skip&&j<=skip+1)continue;
                if(!(blockers[j].pair&~moved)){
                    if(!--needed)return true;
                    ++j;
                }
            }
            return false;
        };
        // Choose close destinations, reserving contiguous space for other
        // wide cards before assigning any single-cell card.
        int pairs=std::popcount(moved&doubles);
        for(bool pair:{true,false})for(int i=0;i<int(others.size());++i){
            if(!(moved&bit(i))||bool(doubles&bit(i))!=pair)continue;
            const auto& source=others[i].rect;
            RECT destination{};
            size_t choice=cells.size();
            long long best=LLONG_MAX;
            for(size_t k=0;k<cells.size();++k){
                if((pair?blockers[k].pair:blockers[k].single)&~moved)continue;
                const auto r=anchored(cells[k],source.right-source.left,source.bottom-source.top);
                const auto d=distance(r,{source.left,source.top});
                if(d>=best||(pair&&!enoughPairs(k,pairs-1)))continue;
                if(std::any_of(result.begin(),result.end(),[&](auto& other){return overlap(r,other.rect);}))continue;
                best=d;choice=k;destination=r;
            }
            if(choice==cells.size())return false;
            occupy(choice,pair);
            if(pair)--pairs;
            if(!EqualRect(&source,&destination))result.push_back({others[i].index,destination});
        }
        return true;
    }
};
} // namespace

GridPlan planGrid(const Layout& moving,POINT proposedTopLeft,const std::vector<GridItem>& others,RECT dock){
    GridPlan plan{};
    if(moving.w<=0||moving.h<=0||moving.scale<=0||IsRectEmpty(&moving.work))return plan;
    const int pitch=std::max(1,px((side+gap)*moving.scale));
    const int inset=px(24*moving.scale);
    const RECT work=moving.work;
    const LONG edge=work.right-inset;
    const bool pair=moving.w>moving.h;
    long long best=LLONG_MAX;
    for(LONG y=work.top+inset;y+moving.h<=work.bottom;y+=pitch){
        for(LONG right=edge;right-moving.h>=work.left;right-=pitch){
            const RECT cell{right-moving.h,y,right,y+moving.h};
            plan.cells.push_back(cell);
            if(pair&&right-pitch-moving.h<work.left)continue;
            const auto r=anchored(cell,moving.w,moving.h);
            const auto d=distance(r,proposedTopLeft);
            if(d<best&&contains(work,r)){best=d;plan.target=r;}
        }
    }
    if(best==LLONG_MAX||overlap(plan.target,dock)||others.size()>=maxCards)return plan;
    Planner planner(others,plan,moving,dock);
    plan.valid=planner.place(planner.choose(),plan.moves);
    if(!plan.valid)plan.moves.clear();
    return plan;
}

namespace {
LRESULT CALLBACK gridProc(HWND window,UINT msg,WPARAM w,LPARAM l){
    if(msg==WM_NCHITTEST)return HTTRANSPARENT;
    if(msg==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
    if(msg==WM_ERASEBKGND)return 1;
    return DefWindowProcW(window,msg,w,l);
}

bool samePlan(const GridPlan& a,const GridPlan& b){
    return a.valid==b.valid&&EqualRect(&a.target,&b.target)&&
        std::equal(a.cells.begin(),a.cells.end(),b.cells.begin(),b.cells.end(),
            [](const RECT& p,const RECT& q){return EqualRect(&p,&q);})&&
        std::equal(a.moves.begin(),a.moves.end(),b.moves.begin(),b.moves.end(),
            [](const GridItem& p,const GridItem& q){return EqualRect(&p.rect,&q.rect);});
}

void guide(Gdiplus::Graphics& g,RECT r,float scale,Gdiplus::Color color,bool dotted=false){
    using namespace Gdiplus;
    const float width=float(r.right-r.left),height=float(r.bottom-r.top);
    if(width<2||height<2)return;
    const float radius=std::min({scale*27.f,width*.5f,height*.5f});
    // Match the continuous corner profile of the widget surface.
    const float reach=std::min({radius*1.42f,width*.5f,height*.5f});
    GraphicsPath path;
    auto turn=[&](float x,float y,float dx,float dy){
        auto p=[&](float a,float b){return PointF(x+reach*(a*dx-b*dy),y+reach*(a*dy+b*dx));};
        constexpr float t=.793700526f,k=.273f;
        path.AddBezier(p(0,0),p(k,0),p(2*t-1,0),p(t,1-t));
        path.AddBezier(p(t,1-t),p(1,2-2*t),p(1,1-k),p(1,1));
    };
    turn(r.right-reach,float(r.top),1,0);
    turn(float(r.right),r.bottom-reach,0,1);
    turn(r.left+reach,float(r.bottom),-1,0);
    turn(float(r.left),r.top+reach,0,-1);
    path.CloseFigure();
    const float stroke=std::max(1.f,scale*(dotted?1.f:2.f));
    Pen line(color,stroke);
    if(dotted){
        constexpr REAL dots[]={1.5f,5.f};
        line.SetDashPattern(dots,2);
        line.SetDashCap(DashCapRound);
        line.SetColor(Color(66,20,32,48));
        g.TranslateTransform(0,stroke);
        g.DrawPath(&line,&path);
        g.TranslateTransform(0,-stroke);
        line.SetColor(color);
    }else{
        SolidBrush wash(Color(30,color.GetRed(),color.GetGreen(),color.GetBlue()));
        g.FillPath(&wash,&path);
        Pen halo(Color(175,255,255,255),stroke+scale*1.6f);
        g.DrawPath(&halo,&path);
    }
    g.DrawPath(&line,&path);
}
} // namespace

struct GridOverlay::Impl {
    HWND hwnd{};
    ULONG_PTR token{};
    GridPlan last;
    RECT work{};
    float scale=0;
    bool create(){
        if(!token){
            Gdiplus::GdiplusStartupInput options;
            if(Gdiplus::GdiplusStartup(&token,&options,nullptr)!=Gdiplus::Ok)return false;
        }
        WNDCLASSW wc{};
        wc.hInstance=GetModuleHandleW(nullptr);
        wc.lpfnWndProc=gridProc;
        wc.lpszClassName=L"LumaTiles.EditGrid";
        if(!RegisterClassW(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
        hwnd=CreateWindowExW(WS_EX_LAYERED|WS_EX_TOPMOST|WS_EX_TOOLWINDOW|
                            WS_EX_NOACTIVATE|WS_EX_TRANSPARENT,wc.lpszClassName,L"",
                            WS_POPUP,0,0,1,1,nullptr,nullptr,wc.hInstance,nullptr);
        return hwnd!=nullptr;
    }
    ~Impl(){
        if(hwnd)DestroyWindow(hwnd);
        if(token)Gdiplus::GdiplusShutdown(token);
    }
    bool render(const GridPlan& plan,const Layout& layout) {
        if(!hwnd&&!create())return false;
        const auto& area=layout.work;
        SIZE size{area.right-area.left,area.bottom-area.top};
        POINT at{area.left,area.top},origin{};
        BITMAPINFO info{};
        auto& head=info.bmiHeader;
        head.biSize=sizeof(head);
        head.biWidth=size.cx;head.biHeight=-size.cy;
        head.biBitCount=32;head.biPlanes=1;head.biCompression=BI_RGB;
        HDC dc=CreateCompatibleDC(nullptr);
        if(!dc)return false;
        void* bytes=nullptr;
        HBITMAP surface=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bytes,nullptr,0);
        if(!surface){DeleteDC(dc);return false;}
        const auto old=SelectObject(dc,surface);
        {
            using namespace Gdiplus;
            Bitmap image(size.cx,size.cy,size.cx*4,PixelFormat32bppPARGB,static_cast<BYTE*>(bytes));
            Graphics g(&image);
            g.Clear(Color(0,0,0,0));
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.TranslateTransform(-float(at.x),-float(at.y));
            const float s=layout.scale;
            // Rasterise the dashed curve only once, regardless of grid size.
            const int pad=px(3*s)+1;
            const int sidePx=layout.h+2*pad;
            Bitmap tile(sidePx,sidePx,PixelFormat32bppPARGB);
            {
                Graphics shape(&tile);
                shape.SetSmoothingMode(SmoothingModeAntiAlias);
                guide(shape,{pad,pad,pad+layout.h,pad+layout.h},s,Color(127,255,255,255),true);
            }
            g.SetCompositingMode(CompositingModeSourceCopy);
            g.SetInterpolationMode(InterpolationModeNearestNeighbor);
            for(const auto& cell:plan.cells){
                if(overlap(cell,plan.target))continue;
                if(plan.valid&&std::any_of(plan.moves.begin(),plan.moves.end(),[&](auto& m){return overlap(cell,m.rect);}))continue;
                g.DrawImage(&tile,INT(cell.left-pad),INT(cell.top-pad),sidePx,sidePx);
            }
            g.SetCompositingMode(CompositingModeSourceOver);
            if(plan.valid)for(const auto& item:plan.moves)guide(g,item.rect,s,Color(209,23,175,155));
            guide(g,plan.target,s,plan.valid?Color(240,22,133,255):Color(245,232,63,60));
        }
        BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
        bool ok=UpdateLayeredWindow(hwnd,nullptr,&at,&size,dc,&origin,0,&blend,ULW_ALPHA)!=FALSE;
        SelectObject(dc,old);DeleteObject(surface);DeleteDC(dc);
        if(ok){
            if(!IsWindowVisible(hwnd))ShowWindow(hwnd,SW_SHOWNOACTIVATE);
            last=plan;work=area;scale=layout.scale;
        }
        return ok;
    }
};

GridOverlay::GridOverlay()=default;
GridOverlay::~GridOverlay()=default;
void GridOverlay::show(const GridPlan& plan,const Layout& moving){
    if(IsRectEmpty(&moving.work)||IsRectEmpty(&plan.target)){hide();return;}
    if(!impl)impl=std::make_unique<Impl>();
    if(impl->scale==moving.scale&&EqualRect(&impl->work,&moving.work)&&samePlan(plan,impl->last))return;
    if(!impl->render(plan,moving))hide();
}
void GridOverlay::hide(){
    // Release the compositor's full-monitor backing surface when dragging stops.
    impl.reset();
}
} // namespace widgets

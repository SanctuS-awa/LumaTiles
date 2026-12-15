#include "../src/widgets/EditGrid.h"
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
using namespace widgets;

void check(bool condition,const char* message){
    if(!condition)throw std::runtime_error(message);
}
bool same(RECT a,RECT b){return EqualRect(&a,&b)!=FALSE;}
bool intersects(RECT a,RECT b){RECT r;return IntersectRect(&r,&a,&b)!=FALSE;}
POINT corner(RECT r){return {r.left,r.top};}
RECT square(int rightColumn,int row,int workRight=738){
    const LONG right=workRight-24-rightColumn*(side+gap);
    const LONG top=24+row*(side+gap);
    return {right-side,top,right,top+side};
}
RECT across(int rightColumn,int row){
    auto rect=square(rightColumn,row);
    rect.left=rect.right-wide;
    return rect;
}
void verify(const GridPlan& plan,const Layout& layout,std::vector<GridItem> others,RECT dock={}){
    check(plan.valid,"placement unexpectedly rejected");
    check(plan.target.right-plan.target.left==layout.w&&plan.target.bottom-plan.target.top==layout.h,
          "target has wrong dimensions");
    std::vector<int> seen;
    for(const auto& [id,r]:plan.moves){
        auto card=std::find_if(others.begin(),others.end(),[&](auto& other){return other.index==id;});
        check(card!=others.end(),"moved unknown card");
        check(std::find(seen.begin(),seen.end(),id)==seen.end(),"card moved twice");
        seen.push_back(id);
        const auto& old=card->rect;
        check(!same(old,r),"unnecessary move");
        check(old.right-old.left==r.right-r.left&&old.bottom-old.top==r.bottom-r.top,
              "moving a neighbour changed its size");
        card->rect=r;
    }
    others.push_back({-1,plan.target});
    for(size_t i=0;i<others.size();++i){
        const auto& r=others[i].rect;
        check(r.left>=layout.work.left&&r.top>=layout.work.top&&
              r.right<=layout.work.right&&r.bottom<=layout.work.bottom,"outside monitor");
        check(!intersects(r,dock),"card obstructs Dock");
        for(size_t j=0;j<i;++j)check(!intersects(r,others[j].rect),"cards overlap");
    }
}
void simple(){
    Layout one{{0,0,738,398},1.f,side,side,26};
    auto two=one;two.w=wide;
    auto p=planGrid(one,{640,-141},{},{});
    verify(p,one,{});
    check(p.cells.size()==8&&same(p.target,square(0,0)),"right/top inset");
    p=planGrid(two,{-2000,5000},{},{});
    verify(p,two,{});
    check(same(p.target,across(2,1)),"bottom left wide target");
    RECT dock=square(0,1);
    p=planGrid(one,corner(dock),{},dock);
    check(!p.valid&&same(p.target,dock)&&p.moves.empty(),"Dock must be reserved");
    Layout tiny{{0,0,60,90},1.f,side,side,26};
    check(!planGrid(tiny,{},{},{}).valid,"too-small screen accepted");
    const std::vector<GridItem> aligned{{12,square(0,0)},{3,square(1,0)},{6,across(2,1)}};
    p=planGrid(one,corner(square(2,0)),aligned,{});
    verify(p,one,aligned);
    check(p.moves.empty(),"unaffected siblings moved");
    p=planGrid(one,corner(square(0,0)),aligned,{});
    verify(p,one,aligned);
    check(p.moves.size()==1&&p.moves[0].index==12&&same(p.moves[0].rect,square(0,1)),
          "nearest free destination");
    p=planGrid(two,corner(across(0,0)),aligned,{});
    verify(p,two,aligned);
    check(p.moves.size()==2&&same(p.target,across(0,0)),"wide target precedence");
    // The two remaining openings are separated. Moving one extra neighbour
    // makes a horizontal pair without reflowing all other rows.
    const std::vector<GridItem> split{{7,across(0,0)},{4,across(2,0)},{3,square(0,1)},
                                     {11,square(1,1)},{9,square(2,1)}};
    p=planGrid(one,corner(square(0,0)),split,{});
    verify(p,one,split);
    check(p.moves.size()==2,"fragmented grid moved too many cards");
    p=planGrid(one,corner(square(0,0)),split,square(3,1));
    check(!p.valid&&p.moves.empty(),"crowded grid must reject the whole transaction");
    auto manual=aligned;
    OffsetRect(&manual[1].rect,17,0);
    p=planGrid(one,corner(square(1,1)),manual,{});
    verify(p,one,manual);
    check(p.moves.size()==1,"pre-existing overlap");
}

// Exhaustive occupancy of a pair of four-column rows. Every free pair
// can be found by counting the runs on each row on both sides of target.
void exhaustive(){
    Layout moving{{0,0,738,398},1.f,side,side,26};
    int cases=0;
    for(unsigned mask=0;mask<256;++mask){
        std::vector<GridItem> others;
        int squares=0,pairs=0;
        for(int i=0;i<8;++i)if(mask&(1u<<i)){
            const bool pair=(i%4!=3)&&(mask&(2u<<i));
            others.push_back({i,pair?across(i%4,i/4):square(i%4,i/4)});
            if(pair){++pairs;++i;}else ++squares;
        }
        for(int span:{1,2})for(int i=0;i<8;++i){
            const int col=i%4;
            if(col+span>4)continue;
            moving.w=span==2?wide:side;
            auto goal=span==2?across(col,i/4):square(col,i/4);
            const auto p=planGrid(moving,corner(goal),others,{});
            const int maxPairs=2+col/2+(4-col-span)/2;
            const bool possible=2*pairs+squares+span<=8&&pairs<=maxPairs;
            check(p.valid==possible,"pair capacity or occupancy error");
            check(same(p.target,goal),"target drifted during packing");
            if(p.valid)verify(p,moving,others);
            else check(p.moves.empty(),"leaked partial changes");
            ++cases;
        }
    }
    std::cout<<cases<<" crowded arrangements, ";
}
void screens(){
    int cases=0;
    for(const auto& work:{RECT{-2560,-180,0,1330},RECT{1940,20,3040,720},RECT{0,-1280,720,0}})
    for(unsigned dpi:{96,120,144,192})
    for(int zoom=minZoom;zoom<=maxZoom;++zoom){
        const auto single=measure(work,dpi,zoom,0);
        const auto large=measure(work,dpi,zoom,2);
        const auto clock=single.rect(single.position(0,{}));
        const auto calendar=single.rect(single.position(1,{}));
        std::vector<GridItem> others{{0,clock},{1,calendar}};
        auto p=planGrid(large,{clock.left+1,clock.top-2},others,{});
        verify(p,large,others);
        check(std::abs(p.target.left-clock.left)<=1&&p.target.top==clock.top,"DPI alignment");
        check(p.moves.size()==2,"did not clear both cells");
        Slot slot;
        large.remember(corner(p.target),slot,L"monitor");
        check(same(large.rect(large.position(2,slot)),p.target),"position did not round trip");
        ++cases;
    }
    std::cout<<cases<<" scale and work area combinations.\n";
}
// Optional interactive-session test, confined to a disposable, inactive
// desktop. No screen capture, mouse movement or desktop switch is needed.
void overlay(){
    const auto name=L"LumaTiles_Grid_Test_"+std::to_wstring(GetCurrentProcessId());
    HDESK desktop=CreateDesktopW(name.c_str(),nullptr,nullptr,0,
        DESKTOP_CREATEWINDOW|DESKTOP_ENUMERATE|DESKTOP_READOBJECTS|DESKTOP_WRITEOBJECTS,nullptr);
    check(desktop&&SetThreadDesktop(desktop),"isolated test desktop unavailable");
    using Clock=std::chrono::steady_clock;
    const auto layout=measure({0,0,2560,1520},144,100,0);
    GridOverlay grid;
    auto a=planGrid(layout,{2020,100},{},{});
    auto b=planGrid(layout,{1510,440},{{5,a.target}},{});
    grid.show(a,layout);
    const HWND hwnd=FindWindowW(L"LumaTiles.EditGrid",nullptr);
    check(hwnd&&IsWindowVisible(hwnd),"no overlay");
    DWORD pid=0;GetWindowThreadProcessId(hwnd,&pid);
    check(pid==GetCurrentProcessId(),"overlay PID mismatch");
    const LONG styles=WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW;
    check((GetWindowLongW(hwnd,GWL_EXSTYLE)&styles)==styles&&GetForegroundWindow()!=hwnd,
          "overlay intercepts input");
    check(SendMessageW(hwnd,WM_NCHITTEST,0,0)==HTTRANSPARENT,"hit testing");
    const DWORD count=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
    const auto start=Clock::now();
    for(int i=0;i<12;++i)grid.show(i%2?a:b,layout);
    const auto next=Clock::now();
    for(int i=0;i<1000;++i)grid.show(a,layout);
    const auto finish=Clock::now();
    check(GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS)==count,"GDI leak");
    grid.hide();
    check(!IsWindow(hwnd),"overlay retained after hide");
    std::cout<<"Overlay on 2560x1520, mean changed "
             <<std::chrono::duration<double,std::milli>(next-start).count()/12<<" ms, 1000 identical "
             <<std::chrono::duration<double,std::milli>(finish-next).count()<<" ms\n";
}
} // namespace

int main(int argc,char** argv){
    try{
        simple();exhaustive();screens();
        if(argc==2&&std::string_view(argv[1])=="--overlay")overlay();
    }
    catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
    return 0;
}

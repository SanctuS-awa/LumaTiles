#include "Dock.h"
#include <windowsx.h>
#include <algorithm>
#include <stdexcept>

namespace dock {
namespace {
constexpr auto className=L"LumaTiles.Settings";
constexpr DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX|WS_CLIPCHILDREN;
using Surface=luma::edge::Surface;
void caption(HWND control,const wchar_t* text){
    wchar_t current[96]{};
    GetWindowTextW(control,current,96);
    if(wcscmp(current,text))SetWindowTextW(control,text);
}
}

bool SettingsWindow::show(){
    if(!hwnd){
        WNDCLASSW cls{};
        cls.style=CS_DBLCLKS;
        cls.hInstance=app.instance;
        cls.lpfnWndProc=proc;
        cls.lpszClassName=className;
        cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        cls.hIcon=LoadIconW(app.instance,MAKEINTRESOURCEW(101));
        if(!RegisterClassW(&cls) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
        // Create on the Dock's monitor so the first layout uses the correct DPI.
        const auto& r=app.display.rcWork;
        if(!CreateWindowExW(WS_EX_APPWINDOW,className,L"LumaTiles 设置",style,
            r.left+12,r.top+12,100,100,nullptr,nullptr,app.instance,this))return false;
        arrange();
        ready=true;
        sync();
        const auto firstPage=app.config.hidden?Dock:Look;
        indicator.x=float(firstPage);
        navigate(firstPage,false);
    }
    ShowWindow(hwnd,IsIconic(hwnd)?SW_RESTORE:SW_SHOW);
    SetForegroundWindow(hwnd);
    return true;
}

void SettingsWindow::close(){
    if(hwnd)DestroyWindow(hwnd);
}

void SettingsWindow::create(){
    using enum Style;
    Page scope=All;
    auto button=[&](int id,const wchar_t* text,int x,int y,int w,int h,Style kind=Button){
        const bool state=kind==Segment||kind==Switch||kind==Nav||kind==Scheme||kind==Swatch;
        HWND b=CreateWindowExW(0,L"BUTTON",text,WS_CHILD|WS_TABSTOP|
            (state?BS_CHECKBOX:BS_PUSHBUTTON),0,0,1,1,hwnd,HMENU(INT_PTR(id)),app.instance,nullptr);
        if(!b || !SetWindowSubclass(b,controlProc,UINT_PTR(kind),DWORD_PTR(this)))
            throw std::runtime_error("settings button");
        controls.push_back({b,kind,scope,x,y,w,h});
    };
    auto group=[&](int first,int x,int y,int w,std::initializer_list<const wchar_t*> labels){
        const int n=int(labels.size());
        int i=0;
        for(auto name:labels){
            const int start=x+w*i/n,end=x+w*(i+1)/n;
            button(first+i,name,start,y,end-start,28,Segment);
            ++i;
        }
    };
    auto slider=[&](int id,const wchar_t* name,int x,int y,int w,int low,int high){
        HWND b=CreateWindowExW(0,TRACKBAR_CLASSW,name,WS_CHILD|WS_TABSTOP|TBS_NOTICKS,
            0,0,1,1,hwnd,HMENU(INT_PTR(id)),app.instance,nullptr);
        if(!b || !SetWindowSubclass(b,controlProc,UINT_PTR(Slider),DWORD_PTR(this)))
            throw std::runtime_error("slider");
        SendMessageW(b,TBM_SETRANGE,FALSE,MAKELPARAM(low,high));
        controls.push_back({b,Slider,scope,x,y,w,36});
    };
    button(Done,L"关闭设置",23,18,20,24,Caption);
    button(Minimize,L"最小化",44,18,20,24,Caption);
    button(Zoom,L"缩放设置窗口",65,18,20,24,Caption);
    search=CreateWindowExW(0,L"EDIT",nullptr,WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL,
        0,0,1,1,hwnd,HMENU(Search),app.instance,nullptr);
    if(!search||!SetWindowSubclass(search,controlProc,Search,DWORD_PTR(this)))throw std::runtime_error("Search");
    SendMessageW(search,EM_SETLIMITTEXT,48,0);
    button(ClearSearch,L"清除搜索",185,58,22,22,History);
    constexpr PCWSTR titles[]={L"外观",L"程序坞",L"固定应用",L"桌面小组件"};
    for(int i=0;i<All;++i)
        button(Navigation+i,titles[i],navX,navY+i*navH,navW,navH,Nav);
    button(Back,L"后退",244,18,34,32,History);
    button(Forward,L"前进",278,18,34,32,History);

    scope=Look;
    button(Theme+1,L"浅色",442,80,108,94,Scheme);
    button(Theme+2,L"深色",559,80,108,94,Scheme);
    button(Theme,L"自动",676,80,108,94,Scheme);
    constexpr PCWSTR shades[]={L"蓝色",L"紫色",L"粉色",L"红色",L"橙色",L"黄色",L"绿色",L"石墨色"};
    for(int i=0;i<8;++i)button(Accent+i,shades[i],536+32*i,190,32,32,Swatch);
    button(ClockPreview,L"按住预览玻璃材质",264,287,208,100,Preview);
    group(Material,504,327,280,{L"均衡",L"清透",L"厚晶"});
    group(WallpaperMode,566,459,224,{L"自动",L"节能",L"静态"});
    button(Wallpaper,L"刷新壁纸",694,518,96,27);

    scope=Dock;
    button(HideDock,L"隐藏程序坞",748,89,46,32,Switch);
    button(Reveal,L"在桌面查看",690,20,118,28);
    button(DockPreview,L"拖动定位，单击管理固定应用",contentX,161,contentW,186,Preview);
    slider(DockSize,L"程序坞图标大小",466,407,322,70,140);
    group(Top,510,464,210,{L"上方",L"左侧",L"右侧"});
    button(Bottom,L"底部",720,464,70,28,Segment);

    scope=Apps;
    button(AddShell,L"从已安装应用选择…",534,73,153,28);
    button(AddFile,L"＋ 添加应用",697,73,111,28,Primary);
    list=CreateWindowExW(0,L"LISTBOX",L"固定应用",
        WS_CHILD|WS_VSCROLL|WS_TABSTOP|LBS_NOINTEGRALHEIGHT|LBS_NOTIFY|
        LBS_EXTENDEDSEL|LBS_OWNERDRAWFIXED|LBS_HASSTRINGS,0,0,1,1,hwnd,HMENU(Pins),app.instance,nullptr);
    if(!list || !SetWindowSubclass(list,controlProc,0,DWORD_PTR(this)))
        throw std::runtime_error("settings list");
    button(Up,L"上移",576,533,70,28);
    button(Down,L"下移",654,533,70,28);
    button(Unpin,L"移除",732,533,76,28,Danger);

    scope=Widgets;
    button(widgets::Show,L"临时显示",619,73,91,27);
    button(widgets::ToggleAll,L"全部隐藏",717,73,91,27);
    for(int i=0;i<widgets::cardCount;++i){
        button(widgets::showCommand(i),widgets::labels[i],748,119+i*50,46,32,Switch);
        switch(i){
        case 0:group(Analog,583,121,144,{L"表盘",L"数字"});break;
        case 1:button(ThisMonth,L"回到本月",635,172,92,26);break;
        case 2:button(widgets::AddItem,L"添加事项…",628,222,99,26);break;
        case 3:
            button(widgets::ChooseCity,L"选择城市…",628,272,99,26);
            button(widgets::UpdateWeather,L"刷新",602,272,58,26);
            button(widgets::ClearCity,L"清除",668,272,59,26,Danger);
            button(widgets::WeatherInfo,L"天气数据由 Open-Meteo 提供 ↗",242,548,217,25,Link);break;
        }
    }
    slider(widgets::Size,L"小组件大小",466,386,322,widgets::minZoom,widgets::maxZoom);
    group(widgets::Ink,566,441,224,{L"自动",L"深色",L"浅色"});
    button(widgets::Lock,L"锁定位置",748,490,46,32,Switch);
    button(widgets::Reset,L"恢复默认布局",692,341,116,27);
    scope=All;
    button(Quit,L"退出 LumaTiles",navX,524,navW,40,Link);

    drop=registerDrop(hwnd,[this](Paths items,POINT){
        if(!app.modal&&!app.desk.modal){
            app.add(std::move(items),app.count());
            navigate(Apps,true);
        }
    },[this](POINT,bool valid){
        if(valid==dropping)return;
        dropping=valid;
        InvalidateRect(hwnd,nullptr,FALSE);
        InvalidateRect(list,nullptr,FALSE);
    });
    if(!drop)DragAcceptFiles(hwnd,TRUE);
}

void SettingsWindow::arrange(const RECT* suggested){
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&info);
    const RECT r=info.rcWork;
    const auto density=GetDpiForWindow(hwnd);
    // Keep the full panel reachable on small work areas and at high scaling.
    dpi=std::max(1,std::min({int(density)*(enlarged?120:100)/100,int((r.right-r.left-12)*96/width),
                                          int((r.bottom-r.top-12)*96/height)}));
    const int w=px(width),h=px(height);
    const LONG x=suggested?suggested->left:(r.left+r.right-w)/2;
    const LONG y=suggested?suggested->top:(r.top+r.bottom-h)/2;
    SetWindowPos(hwnd,nullptr,std::clamp(x,r.left,std::max(r.left,r.right-w)),
        std::clamp(y,r.top,std::max(r.top,r.bottom-h)),w,h,SWP_NOZORDER|SWP_NOACTIVATE);
    appearance();
    for(const auto& c:controls){
        auto box=rect(c.x,c.y,c.w,c.h);
        MoveWindow(c.hwnd,box.left,box.top,box.right-box.left,box.bottom-box.top,FALSE);
    }
    SendMessageW(list,LB_SETITEMHEIGHT,0,px(44));
    MoveWindow(list,px(256),px(121),px(800)-px(256),9*px(44),FALSE);
    MoveWindow(search,px(49),px(60),px(134),px(19),TRUE);
    if(ready)showControls();
    RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
}

int SettingsWindow::scaleOf(int id)const{
    if(slide.hwnd==child(id))return int(SendMessageW(slide.hwnd,TBM_GETPOS,0,0));
    return id==DockSize?iconPercent(app.config.size,app.config.iconScale):app.desk.state.zoom;
}
void SettingsWindow::setScale(int id,int value){
    if(app.gesture||app.modal||app.desk.modal||value==scaleOf(id)){sync();return;}
    if(id==DockSize){
        auto& cfg=app.config;
        cfg.iconScale=std::clamp(value,70,140);
        for(int i=0;i<3;++i)if(iconPercent(i,0)==cfg.iconScale){cfg.size=i;cfg.iconScale=0;break;}
        app.changed();app.place();
    }else app.desk.setZoom(value);
    sync();
}
void SettingsWindow::slideTo(int x){
    auto w=slide.hwnd;
    if(!w)return;
    RECT r{};GetClientRect(w,&r);
    int low=int(SendMessageW(w,TBM_GETRANGEMIN,0,0)),high=int(SendMessageW(w,TBM_GETRANGEMAX,0,0));
    const int pad=px(16),span=std::max(1,int(r.right)-2*pad);
    int value=low+MulDiv(std::clamp(x-slide.grip-pad,0,span),high-low,span);
    if(value!=int(SendMessageW(w,TBM_GETPOS,0,0))){
        SendMessageW(w,TBM_SETPOS,FALSE,value);
        InvalidateRect(w,nullptr,FALSE);
        if(GetDlgCtrlID(w)==DockSize)InvalidateRect(child(DockPreview),nullptr,FALSE);
        auto percentage=rect(374,page==Dock?405:385,88,40);
        InvalidateRect(hwnd,&percentage,FALSE);
    }
}
void SettingsWindow::finishSlide(bool save){
    if(!slide.hwnd)return;
    const auto w=slide.hwnd;
    int initial=slide.initial,value=int(SendMessageW(w,TBM_GETPOS,0,0));
    slide={};
    if(GetCapture()==w)ReleaseCapture();
    if(save&&value!=initial)setScale(GetDlgCtrlID(w),value);
    else sync();
}
void SettingsWindow::searchChanged(){
    wchar_t query[50]{};
    GetWindowTextW(search,query,50);
    constexpr PCWSTR keywords[]={
        L"外观 深色 浅色 自动 主题 强调色 色彩 玻璃材质 均衡 清透 厚晶 动态壁纸 节能 静态 刷新 wallpaper theme",
        L"程序坞 dock 图标 大小 尺寸 位置 底部 隐藏 显示 隐藏程序坞 停靠 缩放",
        L"固定应用 启动 添加 移除 排序 快捷方式 app",
        L"桌面小组件 时钟 日历 提醒事项 天气 城市 字体 颜色 大小 锁定 布局 widget"};
    matches=0;
    for(int i=0;i<All;++i)if(!*query||FindStringOrdinal(FIND_FROMSTART,keywords[i],-1,query,-1,TRUE)>=0)
        matches|=1<<i;
    showControls();
    RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
}
void SettingsWindow::navigate(Page next,bool focus,bool record){
    if(GetWindowTextLengthW(search))SetWindowTextW(search,L"");
    if(record&&(history.empty()||history[historyPos]!=next)){
        history.resize(historyPos+1);
        if(history.size()>=48)history.erase(history.begin());
        history.push_back(next);historyPos=int(history.size())-1;
    }
    EnableWindow(child(Back),historyPos>0);
    EnableWindow(child(Forward),historyPos+1<int(history.size()));
    if(page!=next){
        if(toggle.hwnd)SendMessageW(toggle.hwnd,WM_CANCELMODE,0,0);
        finishSlide(false);
        finishPlacement(false);
        if(clockDown){clockDown=false;ReleaseCapture();}
        page=next;
        force={};
        hovered=nullptr;
    }
    showControls();
    if(focus)SetFocus(child(Navigation+int(page)));
    scheduleClock();
    animate();
    RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
}

void SettingsWindow::showControls(){
    const bool city=!app.desk.state.city.empty();
    int slot=0;
    const bool filtering=GetWindowTextLengthW(search)>0;
    // Hiding children removes them from the native tab order as well.
    for(auto& c:controls){
        const int id=GetDlgCtrlID(c.hwnd);
        if(c.style==Style::Nav){
            int i=id-Navigation;
            const bool match=(matches&(1<<i))!=0;
            if(match){
                c.y=navY+slot++*navH;
                MoveWindow(c.hwnd,px(c.x),px(c.y),px(c.x+c.w)-px(c.x),px(c.y+c.h)-px(c.y),FALSE);
            }
            SendMessageW(c.hwnd,BM_SETCHECK,i==page&&!filtering?BST_CHECKED:BST_UNCHECKED,0);
            ShowWindow(c.hwnd,match?SW_SHOWNA:SW_HIDE);
            continue;
        }
        if(id==ClearSearch){ShowWindow(c.hwnd,filtering?SW_SHOWNA:SW_HIDE);continue;}
        if(id==widgets::ChooseCity){
            MoveWindow(c.hwnd,px(city?496:c.x),px(c.y),px(c.w),px(c.h),FALSE);
        }
        const bool needsCity=id==widgets::ClearCity||id==widgets::UpdateWeather;
        const bool needsPins=id==Up||id==Down||id==Unpin;
        const bool visible=(c.page==All||c.page==page)&&(!needsCity||city)&&(!needsPins||app.count())&&
            (id!=Reveal||!app.config.hidden);
        if(visible!=bool(GetWindowLongPtrW(c.hwnd,GWL_STYLE)&WS_VISIBLE))
            ShowWindow(c.hwnd,visible?SW_SHOWNA:SW_HIDE);
    }
    ShowWindow(list,page==Apps?SW_SHOWNA:SW_HIDE);
}

void SettingsWindow::positionPreview(POINT p){
    if(!drag.active)return;
    int dx=p.x-drag.start.x,dy=p.y-drag.start.y;
    if(!drag.moved&&std::max(std::abs(dx),std::abs(dy))<px(4))return;
    drag.moved=true;
    auto axis=[&](int value,int space,int span){
        const int lo=px(18),hi=space-span-lo;
        Snap snap;
        const LONG aligned=snap.adjust(value,lo,hi,dpi/96.f,true);
        return snap.anchor==2?.5:Snap::fraction(aligned,lo,hi,.5);
    };
    const auto& box=drag.origin;
    drag.x=axis(box.left+dx,preview.w,box.right-box.left);
    drag.y=axis(box.top+dy,preview.h,box.bottom-box.top);
    InvalidateRect(child(DockPreview),nullptr,FALSE);
}

void SettingsWindow::finishPlacement(bool commit){
    if(!drag.active)return;
    auto state=drag;
    drag={};
    if(GetCapture()==child(DockPreview))ReleaseCapture();
    animate();
    InvalidateRect(child(DockPreview),nullptr,FALSE);
    if(!commit||app.gesture||app.modal||app.desk.modal)return;
    if(!state.moved){command(DockPreview);return;}
    app.config.x=state.x;app.config.y=state.y;
    app.config.monitor=app.display.szDevice;
    app.manual=app.layer;
    app.changed();app.place(true);
}

void SettingsWindow::scheduleClock(){
    KillTimer(hwnd,minuteTimer);
    if(page!=Look||IsIconic(hwnd))return;
    SYSTEMTIME t{};GetLocalTime(&t);
    SetTimer(hwnd,minuteTimer,60020-t.wSecond*1000-t.wMilliseconds,nullptr);
}

void SettingsWindow::animate(){
    if(!lastTick)lastTick=GetTickCount64();
    SetTimer(hwnd,springTimer,15,nullptr);
}

void SettingsWindow::updateThumbs(){
    for(auto& c:controls){
        float goal=-1;
        if(c.style==Style::Switch){
            goal=SendMessageW(c.hwnd,BM_GETCHECK,0,0)==BST_CHECKED?1.f:0.f;
        }else if(c.style==Style::Segment){
            // Each button draws its own clipped portion of the same selection.
            for(const auto& other:controls)
                if(other.style==c.style&&other.page==c.page&&other.y==c.y&&
                   SendMessageW(other.hwnd,BM_GETCHECK,0,0)==BST_CHECKED){
                    goal=float(other.x);break;
                }
        }else continue;
        if(goal==c.goal)continue;
        if(c.goal<0||goal<0||page!=c.page||contrast||app.reduced||!IsWindowVisible(hwnd))
            c.thumb={goal,0};
        else animate();
        c.goal=goal;
    }
}

void SettingsWindow::tick(){
    auto now=GetTickCount64();
    float dt=std::min(.064f,(now-lastTick)*.001f);lastTick=now;
    const bool instant=app.reduced||contrast||IsIconic(hwnd);
    auto pushed=[&](int id){return (SendMessageW(child(id),BM_GETSTATE,0,0)&BST_PUSHED)!=0;};
    int held=-1;
    for(int i=0;i<All;++i)if(pushed(Navigation+i))held=i;
    const float dest=held>=0?float(held):float(page);
    const float old=indicator.x,p=force.x,n=navForce.x;
    bool moving=indicator.step(dest,dt,31,instant);
    moving|=navForce.step(held>=0?1.f:0.f,dt,41,instant);
    const bool holding=drag.active||clockDown||pushed(ClockPreview)||pushed(DockPreview);
    moving|=force.step(holding?1.f:0.f,dt,39,instant);
    if(old!=indicator.x||n!=navForce.x){
        for(int i=0;i<All;++i)InvalidateRect(child(Navigation+i),nullptr,FALSE);
        // The lens shadow also reaches the margins owned by the parent.
        if(indicator.x==dest&&!indicator.v&&navForce.x==(held>=0?1.f:0.f)&&!navForce.v){
            auto margins=rect(9,navY-22,215,navH*All+44);
            InvalidateRect(hwnd,&margins,FALSE);
        }
    }
    if(p!=force.x && (page==Look||page==Dock))
        InvalidateRect(child(page==Look?ClockPreview:DockPreview),nullptr,FALSE);
    for(auto& c:controls){
        if(c.goal<0||(c.thumb.x==c.goal&&!c.thumb.v))continue;
        moving|=c.thumb.step(c.goal,dt,41,instant||page!=c.page);
        InvalidateRect(c.hwnd,nullptr,FALSE);
    }
    if(!moving){KillTimer(hwnd,springTimer);lastTick=0;}
}

void SettingsWindow::syncList(){
    std::vector<std::wstring> labels;
    for(int i=0;i<app.count();++i)labels.push_back(app.title(i));
    if(paths!=app.config.paths||names!=labels){
        Paths selected;
        for(int i=0;i<int(paths.size());++i)
            if(SendMessageW(list,LB_GETSEL,i,0)>0)selected.push_back(paths[i]);
        const auto first=SendMessageW(list,LB_GETTOPINDEX,0,0);
        auto caret=SendMessageW(list,LB_GETCARETINDEX,0,0);
        const bool visible=IsWindowVisible(list)!=FALSE;
        if(visible)SendMessageW(list,WM_SETREDRAW,FALSE,0);
        SendMessageW(list,LB_RESETCONTENT,0,0);
        paths=app.config.paths;
        names=std::move(labels);
        for(int i=0;i<int(names.size());++i){
            SendMessageW(list,LB_ADDSTRING,0,LPARAM(names[i].c_str()));
            if(std::find(selected.begin(),selected.end(),paths[i])!=selected.end()){
                SendMessageW(list,LB_SETSEL,TRUE,i);
                caret=i;
            }
        }
        if(!names.empty()){
            SendMessageW(list,LB_SETCARETINDEX,std::clamp<int>(int(caret),0,int(names.size())-1),FALSE);
            SendMessageW(list,LB_SETTOPINDEX,first,0);
        }
        if(visible)SendMessageW(list,WM_SETREDRAW,TRUE,0);
    }
    InvalidateRect(list,nullptr,TRUE);
    updateSelection();
}

void SettingsWindow::updateSelection(){
    const int n=app.count();
    const bool any=SendMessageW(list,LB_GETSELCOUNT,0,0)>0;
    EnableWindow(child(Up),any && !SendMessageW(list,LB_GETSEL,0,0));
    EnableWindow(child(Down),any && !SendMessageW(list,LB_GETSEL,n-1,0));
    EnableWindow(child(Unpin),any);
    auto status=rect(contentX,526,310,55);
    InvalidateRect(hwnd,&status,FALSE);
}

void SettingsWindow::editPins(int cmd){
    int rows[MaxPins]{};
    const int n=int(SendMessageW(list,LB_GETSELITEMS,MaxPins,LPARAM(rows)));
    if(!IsWindowEnabled(child(cmd))||n<=0||paths!=app.config.paths)return;
    auto& pins=app.config.paths;
    auto& entries=app.entries;
    // Iterate in movement order to preserve contiguous and disjoint selections.
    for(int i=0;i<n;++i){
        int row=rows[cmd==Up?i:n-1-i];
        if(cmd==Unpin){
            pins.erase(pins.begin()+row);
            entries.erase(entries.begin()+row);
        }else{
            int to=row+(cmd==Up?-1:1);
            std::swap(pins[row],pins[to]);
            std::swap(entries[row],entries[to]);
        }
    }
    if(cmd==Unpin)for(int i=0;i<app.count();++i)entries[i].x={float(i),0};
    app.changed();
    app.arranged();
    if(cmd!=Unpin)SendMessageW(list,LB_SETCARETINDEX,cmd==Up?rows[0]-1:rows[n-1]+1,FALSE);
}

void SettingsWindow::sync(){
    if(!ready)return;
    const auto& s=app.desk.state;
    const auto& cfg=app.config;
    const auto& weather=app.desk.cards[3].view.weather;
    const bool any=std::any_of(s.slots.begin(),s.slots.end(),[](const auto& v){return v.visible;});
    caption(child(widgets::ToggleAll),any?L"全部隐藏":L"全部显示");
    caption(child(widgets::ChooseCity),s.city.empty()?L"选择城市…":L"更换城市…");
    if(page!=Look)showControls();
    for(const auto& c:controls){
        const int id=GetDlgCtrlID(c.hwnd);
        bool enabled=true,checked=false;
        if(c.style==Style::History||c.style==Style::Nav)continue;
        if(id==AddFile||id==AddShell)enabled=app.count()<MaxPins;
        if(id==Reveal||id==DockPreview)enabled=!cfg.hidden;
        if(id==HideDock)checked=cfg.hidden;
        if(c.style==Style::Scheme)checked=cfg.theme==id-Theme;
        if(c.style==Style::Swatch)checked=cfg.accent==id-Accent;
        if(c.style==Style::Slider&&slide.hwnd!=c.hwnd)
            SendMessageW(c.hwnd,TBM_SETPOS,FALSE,scaleOf(id));
        if(id==Up||id==Down||id==Unpin)continue;
        if(c.page==Widgets){
            enabled=app.desk.awake;
            if(id==widgets::ClearCity)enabled&=!s.city.empty();
            if(id==widgets::ChooseCity)enabled&=s.slots[3].visible;
            if(id==widgets::UpdateWeather)enabled&=!s.city.empty()&&!weather.loading&&s.slots[3].visible;
            if(id==widgets::Show)enabled&=any;
        }
        if(id>=Material&&id<Material+3)checked=id-Material==cfg.material;
        if(id>=WallpaperMode&&id<WallpaperMode+3)checked=id-WallpaperMode==cfg.wallpaperMode;
        if(id==Bottom)checked=cfg.x==.5&&cfg.y==1;
        if(id==Top)checked=cfg.x==.5&&cfg.y==0;
        if(id==Left)checked=cfg.x==0&&cfg.y==.5;
        if(id==Right)checked=cfg.x==1&&cfg.y==.5;
        if(id==Analog||id==Digital)checked=(id==Digital)==s.digital;
        if(id==widgets::Lock)checked=s.locked;
        if(id>=widgets::Ink&&id<widgets::Ink+3)checked=id-widgets::Ink==s.inkMode;
        for(int i=0;i<widgets::cardCount;++i)if(id==widgets::showCommand(i))checked=s.slots[i].visible;
        if(c.style==Style::Segment||c.style==Style::Switch||c.style==Style::Scheme||c.style==Style::Swatch)
            SendMessageW(c.hwnd,BM_SETCHECK,checked?BST_CHECKED:BST_UNCHECKED,0);
        EnableWindow(c.hwnd,enabled);
        InvalidateRect(c.hwnd,nullptr,FALSE);
    }
    updateThumbs();
    syncList();
    InvalidateRect(hwnd,nullptr,FALSE);
}

void SettingsWindow::command(int id){
    if(!ready||app.gesture||app.modal||app.desk.modal)return;
    if(id==ClearSearch){SetWindowTextW(search,L"");SetFocus(search);return;}
    if(id==Zoom){enlarged=!enlarged;arrange();return;}
    if(id==Back||id==Forward){
        int next=historyPos+(id==Back?-1:1);
        if(next>=0&&next<int(history.size())){historyPos=next;navigate(history[next],true,false);}
        return;
    }
    if(id==Minimize){ShowWindow(hwnd,SW_MINIMIZE);return;}
    if(id>=Navigation&&id<Navigation+int(All)){navigate(Page(id-Navigation),true);return;}
    if(id==ClockPreview)return;
    if(id==DockPreview){
        navigate(Apps,true);
        if(!app.count())app.choose(false,hwnd);
        return;
    }
    if(id==Done||id==IDCANCEL){close();return;}
    if(id==Quit){PostMessageW(app.window,WM_CLOSE,0,0);return;}
    if(id==Pins){updateSelection();return;}
    if(!IsWindowEnabled(child(id)))return;
    using namespace widgets;
    if(id>=Material && id<Material+3)app.selectMaterial(id-Material);
    else if(id==HideDock)app.setHidden(!app.config.hidden);
    else if((id>=Theme&&id<Theme+3)||(id>=Accent&&id<Accent+8)){
        if(id>=Accent)app.config.accent=id-Accent;
        else app.config.theme=id-Theme;
        appearance();app.changed();
    }else if(id>=WallpaperMode && id<WallpaperMode+3){
        if(app.config.wallpaperMode==id-WallpaperMode)return;
        app.config.wallpaperMode=id-WallpaperMode;
        app.changed();
        if(app.config.wallpaperMode==2)app.refreshWallpaper(true);
        else app.wallpaperModeChanged();
    }else if(id==Top||id==Left||id==Right||id==Bottom){
        app.anchor(id==Top?Surface::Top:id==Left?Surface::Left:id==Right?Surface::Right:Surface::Bottom);
    }else if(id==Wallpaper){
        app.refreshWallpaper(true);
        caption(child(Wallpaper),app.blocked()?L"稍后刷新":app.background.view()?L"已刷新":L"简化材质");
        EnableWindow(child(Wallpaper),FALSE);
        SetTimer(hwnd,Wallpaper,1800,nullptr);
        return;
    }
    else if(id==Reveal)app.reveal();
    else if(id==AddFile||id==AddShell)app.choose(id==AddShell,hwnd);
    else if(id==Up||id==Down||id==Unpin)editPins(id);
    else if(id==ThisMonth)app.desk.cards[1].activate(widgets::Today);
    else if(id==Analog||id==Digital){
        if(app.desk.state.digital!=(id==Digital))app.desk.settingsCommand(ToggleDisplay,hwnd);
    }else app.desk.settingsCommand(id,hwnd);
    sync();
}

bool SettingsWindow::translate(MSG& msg){
    if(!ready||msg.message<WM_KEYFIRST||msg.message>WM_KEYLAST||
       (msg.hwnd!=hwnd&&!IsChild(hwnd,msg.hwnd)))return false;
    if(msg.message==WM_KEYDOWN){
        if(msg.wParam==VK_ESCAPE){
            if(toggle.hwnd)SendMessageW(toggle.hwnd,WM_CANCELMODE,0,0);
            else if(slide.hwnd)finishSlide(false);
            else if(GetWindowTextLengthW(search)){SetWindowTextW(search,L"");SetFocus(search);}
            else if(drag.active)finishPlacement(false);
            else if(GetCapture()==child(ClockPreview))ReleaseCapture();
            else close();
            return true;
        }
        if(msg.wParam>='1'&&msg.wParam<='4'&&GetKeyState(VK_CONTROL)<0){
            navigate(Page(msg.wParam-'1'),true);return true;
        }
        const int id=GetDlgCtrlID(msg.hwnd);
        if(msg.wParam=='F'&&GetKeyState(VK_CONTROL)<0){
            SetFocus(search);SendMessageW(search,EM_SETSEL,0,-1);return true;
        }
        if(id==Search&&msg.wParam==VK_RETURN){
            for(int i=0;i<All;++i)if(matches&(1<<i)){navigate(Page(i),true);break;}
            return true;
        }
        if(id==DockSize||id==widgets::Size){
            if(msg.wParam!=VK_TAB)return false;
        }
        if(msg.wParam==VK_BACK&&id!=Search){command(Back);return true;}
        if(id>=Navigation && id<Navigation+int(All) && (msg.wParam==VK_UP||msg.wParam==VK_DOWN)){
            navigate(Page((id-Navigation+(msg.wParam==VK_UP?All-1:1))%All),true);return true;
        }
        if(msg.wParam==VK_LEFT||msg.wParam==VK_RIGHT){
            auto pos=std::find_if(controls.begin(),controls.end(),[&](const auto& c){return c.hwnd==msg.hwnd;});
            if(pos!=controls.end()&&pos->style==Style::Segment){
                auto next=pos+(msg.wParam==VK_LEFT?-1:1);
                if(next!=controls.end() && next->page==page && next->style==Style::Segment &&
                   pos->y==next->y && IsWindowEnabled(next->hwnd)){
                    SetFocus(next->hwnd);
                    SendMessageW(next->hwnd,BM_CLICK,0,0);
                }
                return true;
            }
        }
        if(msg.hwnd==list){
            if(msg.wParam=='A'&&GetKeyState(VK_CONTROL)<0){
                SendMessageW(list,LB_SETSEL,TRUE,-1);updateSelection();return true;
            }
            if(msg.wParam==VK_DELETE){if(!(msg.lParam&(1LL<<30)))command(Unpin);return true;}
            if((msg.wParam==VK_UP||msg.wParam==VK_DOWN)&&GetKeyState(VK_CONTROL)<0){
                command(msg.wParam==VK_UP?Up:Down);return true;
            }
        }else if(msg.wParam==VK_RETURN && msg.hwnd!=hwnd){
            if(!(msg.lParam&(1LL<<30)))SendMessageW(msg.hwnd,BM_CLICK,0,0);
            return true;
        }
    }
    return IsDialogMessageW(hwnd,&msg)!=FALSE;
}

LRESULT SettingsWindow::handle(UINT msg,WPARAM wp,LPARAM lp){
    switch(msg){
    case WM_NCCALCSIZE:return 0;
    case WM_NCHITTEST:{
        POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};ScreenToClient(hwnd,&p);
        if(ChildWindowFromPointEx(hwnd,p,CWP_SKIPINVISIBLE|CWP_SKIPTRANSPARENT)!=hwnd)return HTCLIENT;
        return p.y<px(51)?HTCAPTION:HTCLIENT;}
    case WM_NCLBUTTONDBLCLK:if(wp==HTCAPTION){command(Zoom);return 0;}break;
    case WM_CREATE:create();return 0;
    case WM_ACTIVATE:
        if(LOWORD(wp)==WA_INACTIVE){
            if(toggle.hwnd)SendMessageW(toggle.hwnd,WM_CANCELMODE,0,0);
            finishSlide(false);
            finishPlacement(false);
            if(GetCapture()==child(ClockPreview))ReleaseCapture();
        }
        break;
    case WM_SIZE:case WM_TIMECHANGE:
        if(ready){scheduleClock();InvalidateRect(child(ClockPreview),nullptr,FALSE);}
        break;
    case WM_CLOSE:close();return 0;
    case WM_TIMER:
        if(wp==springTimer){tick();return 0;}
        if(wp==minuteTimer){scheduleClock();InvalidateRect(child(ClockPreview),nullptr,FALSE);return 0;}
        if(wp==Wallpaper){
            KillTimer(hwnd,Wallpaper);
            caption(child(Wallpaper),L"刷新壁纸");
            EnableWindow(child(Wallpaper),TRUE);
        }
        return 0;
    case WM_DESTROY:
        ready=false;
        drag={};clockDown=false;slide={};toggle={};
        history.clear();historyPos=-1;matches=15;
        page=Look;lastTick=0;indicator={};force={};navForce={};
        if(drop)RevokeDragDrop(hwnd);
        drop=dropping=false;
        return 0;
    case WM_NCDESTROY:{
        auto current=hwnd;
        release();controls.clear();paths.clear();names.clear();
        hwnd=list=hovered=search=nullptr;
        return DefWindowProcW(current,msg,wp,lp);}
    case WM_SETTINGCHANGE:
        if(wp==SPI_SETDESKWALLPAPER)break;
        [[fallthrough]];
    case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:
        if(ready){appearance();RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);}
        return 0;
    case WM_DPICHANGED:if(ready)arrange(reinterpret_cast<RECT*>(lp));return 0;
    case WM_DISPLAYCHANGE:if(ready)arrange();return 0;
    case WM_ERASEBKGND:return 1;
    case WM_PAINT:{
        PAINTSTRUCT ps{};auto dc=BeginPaint(hwnd,&ps);
        if(ready)draw(dc);
        EndPaint(hwnd,&ps);return 0;}
    case WM_CTLCOLOREDIT:
        SetTextColor(HDC(wp),colors.ink);SetBkColor(HDC(wp),searchFill);return LRESULT(editBrush);
    case WM_CTLCOLORLISTBOX:return LRESULT(listBrush);
    case WM_DRAWITEM:
        if(ready && wp==Pins)drawPin(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));
        return TRUE;
    case WM_MEASUREITEM:
        reinterpret_cast<MEASUREITEMSTRUCT*>(lp)->itemHeight=px(44);return TRUE;
    case WM_COMMAND:
        if(LOWORD(wp)==Search){if(ready&&HIWORD(wp)==EN_CHANGE)searchChanged();return 0;}
        if((LOWORD(wp)==Pins&&HIWORD(wp)==LBN_SELCHANGE)||HIWORD(wp)==BN_CLICKED)
            command(LOWORD(wp));
        return 0;
    case WM_DROPFILES:app.dropFiles(HDROP(wp));navigate(Apps,true);return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

LRESULT CALLBACK SettingsWindow::proc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
    auto self=reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(w,GWLP_USERDATA));
    if(msg==WM_NCCREATE){
        self=static_cast<SettingsWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(w,GWLP_USERDATA,LONG_PTR(self));
        self->hwnd=w;
    }
    if(!self)return DefWindowProcW(w,msg,wp,lp);
    try{return self->handle(msg,wp,lp);}
    catch(...){
        if(msg==WM_CREATE)return -1;
        self->app.notify(L"无法完成设置操作，请重试。");
        return 0;
    }
}
}

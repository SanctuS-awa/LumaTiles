// Native controls remain in the tab order. The same palette, radii, fonts and
// DPI conversion as the rest of Settings are used for these two panes.
void SettingsWindow::drawWidgetPane(HDC out){
    const auto& c=colors;
    const auto& state=app.desk.state;
    auto text=[&](int x,int y,int w,int h,const std::wstring& value,HFONT font,COLORREF color,UINT align=DT_LEFT){
        label(out,rect(x,y,w,h),font,color,value,align);
    };
    auto card=[&](int left,int w,int h){
        roundBox(out,rect(left,105,w,h),px(groupRadius),c.card,contrast?c.line:mix(c.canvas,c.ink,dark?.1f:.07f));
    };
    auto divider=[&](int x,int y,int w){
        RECT r=rect(x,y,w,1);r.bottom=r.top+1;fill(out,r,c.line);
    };
    if(widgetPane==Sizes){
        text(250,72,245,30,L"每个小组件的尺寸",heading,c.ink);
        card(contentX,contentW,380);
        constexpr PCWSTR icons[]={L"\uE823",L"\uE787",L"\uE9D5",L"\uE706",L"\uE8D6"};
        constexpr COLORREF hues[]={RGB(69,75,89),RGB(241,73,77),RGB(239,145,34),RGB(26,151,237),RGB(232,51,88)};
        constexpr PCWSTR descriptions[][2]={{L"表盘或数字时钟",nullptr},
            {L"月历与日期标记",L"月历与特殊日期列表"},
            {L"紧凑清单",L"为较长的事项留出空间"},
            {L"当前天气与高低温",L"当前天气与六小时预报"},
            {nullptr,L"封面、歌词和播放控制"}};
        for(int i=0;i<widgets::cardCount;++i){
            const int mid=143+i*76;
            if(i)divider(311,mid-38,477);
            const bool wide=state.isWide(widgets::Kind(i));
            badge(out,rect(269,mid-15,30,30),hues[i],icons[i],glyph,contrast);
            text(314,mid-23,230,25,widgets::labels[i],heading,c.ink);
            text(314,mid,235,22,descriptions[i][wide],captionFont,c.muted);
            if(i==0||i==4)
                text(565,mid-14,216,28,wide?L"固定为 1 × 2":L"固定为 1 × 1",body,c.muted,DT_RIGHT);
        }
        text(251,495,550,27,L"1 × 1 占一格，1 × 2 横向占两格。要同时放大或缩小所有组件，请到「常规」调整整体缩放。",captionFont,c.muted);
        return;
    }
    text(250,72,260,30,editingDate<0?L"标记日期":L"编辑日期",heading,c.ink);
    text(536,72,260,30,L"已标记的日期",heading,c.ink);
    card(248,272,418);card(534,274,418);
    const auto& t=selectedDay;
    text(266,116,132,32,std::to_wstring(t.wYear)+L" 年 "+std::to_wstring(t.wMonth)+L" 月",heading,c.ink);
    divider(265,362,238);
    const auto weekday=std::chrono::weekday{std::chrono::sys_days{std::chrono::year{t.wYear}/unsigned(t.wMonth)/int(t.wDay)}};
    const auto day=std::to_wstring(t.wMonth)+L" 月 "+std::to_wstring(t.wDay)+L" 日   星期"+L"日一二三四五六"[weekday.c_encoding()];
    text(266,370,237,28,day,body,c.ink);
    roundBox(out,rect(264,403,240,36),px(itemRadius),c.card,GetFocus()==dateTitle?accent:c.line);
    if(state.dates.empty()){
        const auto b=contrast?c.line:mix(c.card,c.accent,.08f);
        roundBox(out,rect(642,231,58,58),px(16),b);
        label(out,rect(642,231,58,58),titleFont,contrast?c.card:c.accent,L"☆",DT_CENTER);
        text(540,300,262,28,L"还没有特殊日期",heading,c.ink,DT_CENTER);
        text(540,330,262,26,L"选一天，记下值得纪念的事。",captionFont,c.muted,DT_CENTER);
    }else{
        divider(551,462,240);
    }
    text(251,532,550,27,L"日期只标记在本地日历中。指向有圆点的日子可查看名称。",captionFont,c.muted);
}

void SettingsWindow::drawDateGrid(HWND w,HDC out){
    using namespace std::chrono;
    RECT r{};GetClientRect(w,&r);
    const auto& c=colors;
    fill(out,r,c.card);
    const auto& t=selectedDay;
    const auto shown=year{t.wYear}/unsigned(t.wMonth);
    const int lead=int(weekday{sys_days{shown/1}}.iso_encoding())-1;
    const int count=int(unsigned((shown/last).day()));
    SYSTEMTIME today{};GetLocalTime(&today);
    constexpr auto weekdays=L"一二三四五六日";
    for(int i=0;i<7;++i)
        label(out,rect(i*34,0,34,24),captionFont,c.muted,std::wstring(1,weekdays[i]),DT_CENTER);
    for(int d=1;d<=count;++d){
        int k=lead+d-1,x=k%7*34,y=24+k/7*29;
        bool selected=d==t.wDay;
        bool current=d==today.wDay&&t.wYear==today.wYear&&t.wMonth==today.wMonth;
        bool marked=std::any_of(app.desk.state.dates.begin(),app.desk.state.dates.end(),[&](auto& e){
            return e.year==t.wYear&&e.month==t.wMonth&&e.day==d;
        });
        if(selected)roundBox(out,rect(x+3,y+1,28,28),px(14),accent);
        else if(current)roundBox(out,rect(x+3,y+1,28,28),px(14),c.tint);
        auto ink=selected?c.onAccent:current?c.accent:k%7>=5?c.muted:c.ink;
        label(out,rect(x,y-(marked?2:0),34,29),current?heading:body,ink,std::to_wstring(d),DT_CENTER);
        if(marked)roundBox(out,rect(x+15,y+22,4,4),px(2),selected?c.onAccent:c.accent);
    }
}

void SettingsWindow::drawDateRow(const DRAWITEMSTRUCT& item){
    const auto& dates=app.desk.state.dates;
    if(item.itemID>=dates.size())return;
    const auto& d=dates[item.itemID];
    const auto& c=colors;
    const RECT r=item.rcItem;
    const HDC out=item.hDC;
    const bool selected=item.itemState&ODS_SELECTED;
    fill(out,r,c.card);
    if(selected)roundBox(out,r,px(itemRadius),contrast?c.accent:c.tint);
    else if(item.itemID+1<dates.size())fill(out,{r.left+px(24),r.bottom-1,r.right-px(12),r.bottom},c.line);
    auto ink=selected&&contrast?c.onAccent:c.ink;
    auto muted=selected&&contrast?c.onAccent:c.muted;
    auto dot=rect(10,21,6,6);OffsetRect(&dot,r.left,r.top);
    roundBox(out,dot,px(3),selected&&contrast?c.onAccent:c.accent);
    auto b=r;b.left+=px(26);b.right-=px(8);
    b.top=r.top+px(4);b.bottom=r.top+px(26);
    label(out,b,body,ink,d.title);
    b.top=r.top+px(25);b.bottom=r.bottom-px(3);
    label(out,b,captionFont,muted,std::to_wstring(d.year)+L" 年 "+std::to_wstring(d.month)+L" 月 "+std::to_wstring(d.day)+L" 日");
    if((item.itemState&ODS_FOCUS)&&!(item.itemState&ODS_NOFOCUSRECT))DrawFocusRect(out,&r);
}

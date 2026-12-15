void SettingsWindow::drawDetails(HDC out){
    const auto& c=colors;
    const auto& d=app.desk;
    const auto& s=d.state;
    const auto& item=widgetRows[detail];
    const int live=d.activeCard(item.index);
    const int kind=detailKind();
    auto text=[&](int x,int y,int w,const std::wstring& value,HFONT font,COLORREF color,UINT align=DT_LEFT){
        label(out,rect(x,y-13,w,26),font,color,value,align);
    };
    auto divider=[&](int y){
        auto b=rect(265,y,523,1);b.bottom=b.top+1;fill(out,b,c.line);
    };
    auto group=[&](int y,int h){
        roundBox(out,rect(contentX,y,contentW,h),px(groupRadius),c.card,contrast?c.line:mix(c.canvas,c.ink,dark?.1f:.07f));
    };
    badge(out,rect(372,67,26,26),item.hue,item.icon,glyph,contrast);
    text(408,80,350,detail==0?L"时间":item.title,heading,c.ink);
    group(116,262);
    text(266,144,285,L"在桌面显示",body,c.ink);
    if(s.desktopHidden)text(505,144,221,L"桌面已暂时隐藏",captionFont,c.muted,DT_RIGHT);
    divider(169);
    text(266,195,242,detail==4?L"在线匹配歌词":L"智能叠放",body,c.ink);
    const int g=s.groupOf(item.index);
    if(g>=0){
        const auto& stack=s.stacks[g];
        text(470,195,256,!stack.pageCount()?L"已移除所有页面":!stack.enabled?L"固定当前页":
            stack.pageCount()==1?L"仅剩一页":stack.automatic?L"按状态自动切换":L"滚动切换页面",captionFont,c.muted,DT_RIGHT);
    }else text(470,195,256,L"优先读取本地歌词",captionFont,c.muted,DT_RIGHT);
    divider(220);
    text(266,246,164,detail==2?L"天气页面":detail==4?L"播放状态":L"当前显示",body,c.ink);
    std::wstring name=widgets::labels[kind];
    if(detail==2&&g>=0){
        const auto& stack=s.stacks[g];
        name=std::to_wstring(stack.active+1)+L" / "+std::to_wstring(stack.members.size())+
            L"    "+(s.cityAt(live).empty()?L"未选城市":s.cityAt(live));
    }
    if(detail==4)name=d.music.summary(d);
    if(detail!=0)text(389,246,detail==2?171:267,name,body,c.muted);
    divider(270);
    text(266,294,187,L"组件尺寸",body,c.ink);
    if(detail==0||detail==4)text(470,294,317,detail==0?L"固定为 1 × 1":L"固定为 1 × 2",body,c.muted,DT_RIGHT);
    divider(320);
    if(detail==0)
        text(266,348,526,L"待机时点数字，滚动选择时、分、秒。开始计时后可翻页。",captionFont,c.muted);
    if(detail==1)text(266,348,265,L"日历与提醒事项",body,c.ink);
    if(detail==2){
        const auto& w=d.cards[live].view.weather;
        const auto msg=s.desktopHidden?L"请先恢复桌面显示":!d.shown(3)?L"请先打开桌面显示":w.loading?L"正在更新…":!w.error.empty()?w.error:
                       w.valid?std::to_wstring(w.temp)+L" °C":L"天气城市";
        text(266,348,210,msg,body,w.error.empty()?c.ink:c.danger);
    }
    if(detail==3)
        text(266,348,519,L"开启叠放时，低电量或刚接通电源会优先显示电池。",captionFont,c.muted);
    if(detail==4)text(266,348,380,L"歌词文件、匹配与时间校准",body,c.ink);
    group(402,119);
    text(266,432,90,L"材质",body,c.ink);
    text(333,432,80,std::to_wstring(scaleOf(TileMaterial))+L"%",body,c.muted,DT_RIGHT);
    divider(462);
    text(266,491,170,L"文字颜色",body,c.ink);
    const auto scope=detail==1||detail==3?name:std::wstring(item.title);
    text(249,537,560,L"材质与文字颜色仅应用于"+scope+L"。",captionFont,c.muted);
}

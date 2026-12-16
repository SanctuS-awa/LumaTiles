void SettingsWindow::drawDetails(HDC out){
    const auto& c=colors;
    const auto& d=app.desk;
    const auto& s=d.state;
    const auto& item=widgetRows[detail];
    const int index=activeIndex(detail);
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
    badge(out,rect(372,66,26,26),item.hue,item.icon,glyph,contrast);
    text(408,79,170,detail==0?L"时钟与倒计时":item.title,heading,c.ink);
    text(577,79,106,groupWide(item.kind)?L"1 × 2":L"1 × 1",captionFont,c.muted,DT_RIGHT);

    const int shift=detailShift();
    group(285+shift,185-shift);
    text(266,304+shift,270,L"在桌面显示",body,c.ink);
    if(s.desktopHidden)text(505,304+shift,221,L"桌面已暂时隐藏",captionFont,c.muted,DT_RIGHT);
    for(int y=322+shift;y<470;y+=37)divider(y);
    if(detail<=3){
        text(266,341+shift,242,L"智能叠放",body,c.ink);
        const int g=s.groupOf(index);
        if(g>=0){
            const auto& stack=s.stacks[g];
            text(442,341+shift,284,!stack.pageCount()?L"已移除所有页面":!stack.enabled?L"固定当前页":
                stack.pageCount()==1?L"仅剩一页":stack.automatic?L"按状态自动切换":L"滚动切换页面",captionFont,c.muted,DT_RIGHT);
        }
        text(266,378+shift,162,detail==2?L"天气页面":L"当前显示",body,c.ink);
        if(detail==2&&g>=0){
            const auto& stack=s.stacks[g];
            text(388,378,183,std::to_wstring(stack.active+1)+L" / "+std::to_wstring(stack.members.size())+
                L"    "+(s.cityAt(index).empty()?L"未选城市":s.cityAt(index)),body,c.muted);
        }else if(detail!=0)text(388,378,160,widgets::labels[kind],body,c.muted);
    }
    if(detail!=0&&detail!=4)text(266,415,187,L"组件尺寸",body,c.ink);
    std::wstring hint;
    switch(detail){
    case 0:hint=L"点桌面上的倒计时数字即可设定时长。";break;
    case 1:
        text(266,452,65,L"勾选色",body,c.ink);
        hint=L"特殊日期只在日历标记，提醒事项可单独勾选。";break;
    case 2:{
        const auto& w=d.cards[weatherPage()].view.weather;
        const auto msg=s.desktopHidden?L"请先恢复桌面显示":!d.shown(3)?L"请先打开桌面显示":
            w.loading?L"正在更新…":!w.error.empty()?w.error:w.valid?std::to_wstring(w.temp)+L" °C":L"天气城市";
        text(266,452,210,msg,body,w.error.empty()?c.ink:c.danger);
        hint=L"点天气卡片查看详情，更换城市只在这里操作。";break;
    }
    case 3:
        text(266,452,214,L"耳机与外设电量",body,c.ink);
        text(462,452,265,L"在电池页显示支持的设备",captionFont,c.muted,DT_RIGHT);
        hint=L"开启智能叠放时，充电或电量低于 20% 会切换到电池页。";break;
    case 4:
        text(266,378,105,L"显示模式",body,c.ink);
        text(364,378,186,L"也可点专辑封面切换",captionFont,c.muted,DT_RIGHT);
        text(266,415,218,L"在线匹配歌词",body,c.ink);
        text(476,415,250,L"优先读取本地歌词",captionFont,c.muted,DT_RIGHT);
        text(266,452,218,L"播放状态",body,c.ink);
        text(434,452,218,d.music.summary(d),body,c.muted,DT_RIGHT);
        hint=L"开启后，缺少本地歌词时会将歌名和歌手发给网易云音乐。";break;
    case 5:
        text(266,452,393,rowSummary(detail),body,c.ink);
        hint=L"仅在本次运行中暂存文件引用，清空不会删除原文件。";break;
    case 6:{
        auto folder=d.photoFolder();
        text(266,452,294,folder.empty()?L"本地照片文件夹":folder,body,c.ink);
        hint=L"选择文件夹后自动轮播，滚轮可切换照片。移除相册会保留原图。";break;
    }
    case 7:
        text(266,452,516,L"点便签直接书写，按 Ctrl + Enter 完成",body,c.ink);
        hint=L"内容只保存在本机，切换桌面布局时仍然保留。";break;
    }
    group(478,84);
    text(266,499,89,detail==1||detail==3?std::wstring(widgets::labels[kind])+L"材质":L"玻璃材质",body,c.ink);
    text(355,499,58,std::to_wstring(scaleOf(TileMaterial))+L"%",body,c.muted,DT_RIGHT);
    divider(520);
    text(266,541,170,L"文字颜色",body,c.ink);
    text(251,575,detail==2?422:551,hint,captionFont,c.muted);
}

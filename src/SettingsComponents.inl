// One settings window. A row opens its own controls without changing the
// selected desktop page, launching another editor, or enabling a hidden card.
int SettingsWindow::detailIndex()const{
    return detail<0?0:app.desk.state.indexOf(widgets::Kind(widgetRows[detail].kind));
}
int SettingsWindow::activeIndex(int row)const{
    if(row<0)return 0;
    const int index=app.desk.state.indexOf(widgets::Kind(widgetRows[row].kind));
    return index<0?-1:app.desk.activeCard(index);
}
int SettingsWindow::detailKind()const{
    const int index=activeIndex(detail);
    return index<0?widgetRows[detail].kind:int(app.desk.state.kindAt(index));
}
int SettingsWindow::rowSwitch(int row)const{
    if(row>=5)return PersonalSwitch+row-5;
    const int kind=widgetRows[row].kind;
    return kind==5?int(widgets::ShowDevices):widgets::showCommand(kind);
}
std::wstring SettingsWindow::rowSummary(int row)const{
    const auto& d=app.desk;
    const auto& s=d.state;
    const int index=activeIndex(row);
    const bool available=index>=0&&index<int(d.cards.size());
    const bool stack=available&&s.stacked(index);
    const std::wstring prefix=stack?L"叠放 · ":L"";
    switch(row){
    case 0:return prefix+(s.countdownAt(index)?L"倒计时":d.displayDigital()?L"数字时钟":L"表盘");
    case 1:case 3:
        if(!available)return L"";
        return prefix+widgets::labels[int(s.kindAt(index))];
    case 2:{
        const auto& card=d.cards[weatherPage()];
        if(card.city().empty())return L"选择城市";
        const auto& w=card.view.weather;
        if(!d.shown(3)||s.desktopHidden)return card.city()+L" · 已暂停";
        if(!w.error.empty())return card.city()+L" · 更新失败";
        if(w.loading)return card.city()+L" · 正在更新";
        if(w.valid)return card.city()+L" · "+std::to_wstring(w.temp)+L"°";
        return card.city()+(card.weather.deferRefresh?L" · 待刷新":L"");
    }
    case 4:return std::wstring(s.musicCover?L"封面优先 · ":L"歌词优先 · ")+d.music.summary(d);
    case 5:return d.shelfCount()?L"已暂存 "+std::to_wstring(d.shelfCount())+L" 项":L"拖入文件，随手取用";
    case 6:{
        const auto folder=d.photoFolder();
        if(folder.empty())return L"选择本地相册";
        const auto name=std::filesystem::path(folder).filename().wstring();
        return name.empty()?folder:name;
    }
    default:return L"在桌面上直接书写";
    }
}
void SettingsWindow::editDesktop(){
    if(!ready||!app.desk.awake)return;
    SetWindowTextW(search,L"");
    detail=-1;widgetPane=General;
    editingDesktop=true;
    if(app.desk.state.desktopHidden)app.desk.setDesktopHidden(false);
    navigate(Widgets,false);
    sync();
    SetFocus(child(widgets::EditDesktop));
}
void SettingsWindow::showComponent(int row){
    if(!ready||!app.desk.awake||row<0||row>=int(std::size(widgetRows)))return;
    if(GetWindowTextLengthW(search))SetWindowTextW(search,L"");
    editingDesktop=false;widgetPane=General;detail=row;
    navigate(Widgets,false);
    sync();
    SetFocus(child(DetailBack));
}
void SettingsWindow::leaveDetail(){
    int prior=std::exchange(detail,-1);
    sync();
    if(prior>=0)SetFocus(child(rowButton(prior)));
}
bool SettingsWindow::detailControl(int id)const{
    if(detail<0)return false;
    const bool weather=detail==2;
    switch(id){
    case DetailBack:case DetailVisible:case TileMaterial:case FollowMaterial:
    case TilePreview:case Compare:return true;
    case DetailStack:return detail<=3;
    case AccessoryPower:return detail==3;
    case ThisMonth:return detail==1&&app.desk.shown(1)&&activeIndex(1)==1;
    case DetailLyrics:case MusicLyricsFirst:case MusicCoverFirst:return detail==4;
    case DetailDate:return detail==1;
    case DetailPrevious:return weather;
    case DetailNext:return detail>=1&&detail<=3;
    case Narrow:case Wide:return detail!=0&&detail!=4;
    case DetailAction:return detail==1||weather||detail==4||detail==5||detail==6;
    case DetailWeatherInfo:return weather;
    case DetailClear:return detail==6?!app.desk.photoFolder().empty():weather&&!app.desk.state.cityAt(weatherPage()).empty();
    case DetailRefresh:return weather&&!app.desk.state.cityAt(weatherPage()).empty();
    default:
        return (id>=TileInk&&id<TileInk+4)||(detail==0&&id>=DetailClock&&id<DetailClock+3)||
            (detail==1&&id>=widgets::TaskTint&&id<widgets::TaskTint+widgets::taskTintCount);
    }
}
void SettingsWindow::previewTile(int percent){
    auto& d=app.desk;
    d.previewKind=percent<0?-1:detailKind();
    d.previewGlass=percent;
    for(auto& card:d.cards)card.dirty=true;
    InvalidateRect(child(TilePreview),nullptr,FALSE);
    InvalidateRect(hwnd,nullptr,FALSE);
}
void SettingsWindow::updateDetails(){
    auto& d=app.desk;
    const auto& s=d.state;
    if(detail<0)return;
    const int group=detailIndex()<0?-1:s.groupOf(detailIndex());
    if(group>=0){
        const auto& g=s.stacks[group];
        const int n=int(g.members.size());
        const auto name=[&](int step){
            int p=(g.active+step+n)%n;
            const auto kind=s.kindAt(g.members[p]);
            if(kind==widgets::Kind::Weather)
                return std::wstring(g.included(p)?L"":L"恢复")+(step<0?L"上一页":L"下一页");
            return std::wstring(g.included(p)?L"切换":L"恢复")+widgets::labels[int(kind)];
        };
        caption(child(DetailPrevious),name(-1).c_str());
        caption(child(DetailNext),name(1).c_str());
    }
    caption(child(DetailAction),detail==5?L"清空暂存架":detail==6?L"选择文件夹…":detail==1?L"添加事项":detail==2?
        (s.cityAt(weatherPage()).empty()?L"选择城市…":L"更换城市…"):L"歌词选项…");
    caption(child(DetailClear),detail==6?L"移除相册":L"清除");
}
bool SettingsWindow::detailCommand(int id){
    auto& d=app.desk;
    if(id>=Component&&id<Component+5){showComponent(id-Component);return true;}
    if(id>=PersonalRow&&id<PersonalRow+3){showComponent(5+id-PersonalRow);return true;}
    if(id>=PersonalSwitch&&id<PersonalSwitch+3){
        d.togglePersonal(widgets::Kind(widgetRows[5+id-PersonalSwitch].kind),hwnd);
        sync();return true;
    }
    if(id==LoginStart){
        if(!app.isolated){
            const bool on=loginMode==startup::Mode::Off;
            const bool ok=startup::setEnabled(on);
            loginMode=startup::mode();
            if(!ok||on!=(loginMode!=startup::Mode::Off))
                MessageBoxW(hwnd,L"无法更改启动项。请检查任务计划程序和同名的启动项。",L"LumaTiles",MB_OK|MB_ICONWARNING);
        }
        sync();return true;
    }
    if(id==Undo){d.undoLayout();return true;}
    if(detail<0||!detailControl(id))return false;
    const int index=detailIndex();
    auto& s=d.state;
    if(id==DetailBack){leaveDetail();return true;}
    if(id==DetailVisible&&detail>=5)d.togglePersonal(widgets::Kind(detailKind()),hwnd);
    else if(id==DetailVisible)d.toggleGroup(index,hwnd);
    else if(id==DetailStack)d.toggleStack(index);
    else if(id==AccessoryPower)d.setAccessoryPower(!s.accessoryPower);
    else if(id==DetailPrevious||id==DetailNext)d.cycleStack(index,id==DetailPrevious?-1:1,true);
    else if(id>=DetailClock&&id<DetailClock+3)d.selectClock(id-DetailClock);
    else if(id==Narrow||id==Wide)d.setWide(widgets::Kind(widgetRows[detail].kind),id==Wide);
    else if(id==DetailAction&&detail==5)d.clearShelf();
    else if(id==DetailAction&&detail==6)d.choosePhotoFolder(hwnd);
    else if(id==DetailClear&&detail==6)d.clearPhotoFolder();
    else if(id==DetailAction)d.settingsCommand(detail==2?widgets::ChooseCity:detail==1?widgets::AddItem:widgets::MusicOptions,hwnd);
    else if(id==DetailRefresh)d.settingsCommand(widgets::UpdateWeather,hwnd);
    else if(id==DetailClear)d.settingsCommand(widgets::ClearCity,hwnd);
    else if(id==DetailLyrics)d.settingsCommand(widgets::MusicOnline,hwnd);
    else if(id==MusicLyricsFirst||id==MusicCoverFirst){
        d.music.setCoverMode(d,id==MusicCoverFirst);
        refreshPreview();
    }
    else if(id==DetailWeatherInfo)d.settingsCommand(widgets::WeatherInfo,hwnd);
    else if(id==DetailDate){detail=-1;widgetPane=Dates;}
    else if(id==FollowMaterial){s.tileGlass[detailKind()]=-1;previewTile(-1);d.save();}
    else if(id>=TileInk&&id<TileInk+4){s.tileInk[detailKind()]=id-TileInk-1;previewTile(-1);d.save();}
    sync();return true;
}
bool SettingsWindow::searchPage(Page section,PCWSTR query,WidgetPane* pane,int* row)const{
    struct Entry{Page section;WidgetPane pane;int row;PCWSTR keywords;};
    static constexpr Entry entries[]={
        {Look,General,-1,L"外观 深色 浅色 自动 主题 强调色 色彩 统一材质 玻璃材质 均衡 清透 厚晶 动态壁纸 节能 静态 刷新 wallpaper theme"},
        {Dock,General,-1,L"程序坞 dock 图标 大小 尺寸 位置 底部 隐藏 显示 隐藏程序坞 停靠 图标缩放"},
        {Apps,General,-1,L"固定应用 添加应用 已安装应用 浏览文件 移除 排序 快捷方式 app"},
        {Widgets,Profiles,-1,L"我的布局 保存布局 保存当前布局"},
        {Widgets,Catalog,-1,L"智能叠放 自动切换 多城市天气 stack"},
        {Widgets,Dates,-1,L"特殊日期 事件 纪念日 生日"},
        {Widgets,Sizes,-1,L"组件尺寸 1×1 1×2 1x1 1x2 横向 方形"},
        {Widgets,General,0,L"时钟 时间 表盘 数字 倒计时 计时器 timer"},
        {Widgets,General,1,L"日历 提醒事项 待办 添加事项 勾选色 勾选颜色 粒子"},
        {Widgets,General,2,L"天气 城市 选择城市 更换城市"},
        {Widgets,General,3,L"系统状态 CPU GPU 内存 电池 电量 充电 硬件 耳机 外设电量 蓝牙"},
        {Widgets,General,4,L"网易云音乐 播放 暂停 在线歌词 同步 显示模式 歌词优先 封面优先 沉浸模式 music lyrics cover"},
        {Widgets,General,5,L"文件暂存架 文件架 暂存区 拖放 shelf files"},
        {Widgets,General,6,L"照片 本地相册 图片 相册文件夹 轮播 photo album"},
        {Widgets,General,7,L"快速便签 备忘录 随手记 笔记 note"},
        {Widgets,General,-1,L"桌面小组件 开机自启 开机启动 登录 Windows 后自动启动 编辑桌面 编辑小组件 调整位置 网格 字体 文字颜色 整体缩放 组件大小 锁定位置 布局 重置布局 暂时隐藏 恢复显示 临时置前 撤销 widget"}
    };
    for(const auto& entry:entries)if(entry.section==section&&
        FindStringOrdinal(FIND_FROMSTART,entry.keywords,-1,query,-1,TRUE)>=0){
        if(pane)*pane=entry.pane;
        if(row)*row=entry.row;
        return true;
    }
    return false;
}

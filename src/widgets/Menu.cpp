#include "App.h"
#include "FixedStacks.h"
namespace widgets {
void Card::command(int cmd,int task,HWND owner){
    auto& a=*app;auto& s=a.state;
    if(a.modal)return;
    if(cmd>=ShowShelf&&cmd<=ShowNote){a.togglePersonal(Kind(int(Kind::Shelf)+cmd-ShowShelf),owner);return;}
    if(cmd==UndoLayout){a.undoLayout();return;}
    if(cmd==WeatherSettings){PostMessageW(a.dock,WM_COMMAND,WeatherSettings,0);return;}
    if(cmd==EditDesktop){a.beginEditing();return;}
    if(cmd==HideCard){a.hideCard(index);return;}
    if(cmd==ChangeWidth){a.resizeWidget(index);return;}
    if(cmd>=20 && cmd<=22){PostMessageW(a.dock,WM_COMMAND,cmd,0);return;}
    if(cmd==OpenSettings||cmd==OpenMaterial){PostMessageW(a.dock,WM_COMMAND,cmd,0);return;}
    if(cmd==Show){a.raise(owner);return;}
    if(cmd==Reset){
        a.rememberLayout(s.capture(L""));
        State defaults;
        useFixedStacks(defaults);
        s.zoom=defaults.zoom;s.locked=false;
        for(auto& group:s.stacks){group.separated.clear();group.removed=0;}
        for(auto& c:a.cards){
            auto& slot=s.slot(c.index);
            const bool personal=personalKind(c.view.kind);
            const bool visible=personal?slot.visible:a.activeCard(c.index)==c.index;
            slot=Slot{visible};
            c.wideFlag()=personal?c.view.kind==Kind::Shelf:defaults.wideAt(c.id);
            c.timing={};
        }
        a.raise(owner);a.save();return;
    }
    if(cmd==Refresh){PostMessageW(a.dock,WM_COMMAND,8,0);return;}
    if(cmd==ToggleAll){
        if(s.anyVisible()||s.desktopHidden)a.setDesktopHidden(!s.desktopHidden);
        return;
    }
    if(cmd==Focus){
        if(id==3&&!view.weather.valid)return;
        SetForegroundWindow(hwnd);SetFocus(hwnd);keyMode=true;
        view.focus=view.countdown?TimerToggle:id==0?ToggleClock:id==1?Today:
            id==3?WeatherDetail:id==4?(view.music.track.canToggle?MusicPlay:MusicLyrics):Add;
        dirty=true;return;
    }
    if(cmd==ToggleDisplay){
        if(id==0&&!a.cycleStack(index,1)&&s.groupOf(index)<0){
            digital()=!digital();a.clock();dirty=true;a.save();
        }
        return;
    }
    if(cmd==UpdateWeather||cmd==WeatherInfo){
        (id==3?weather:a.cards[a.activeCard(3)].weather).command(a,cmd,owner);return;
    }
    if(cmd==MusicOptions||cmd==MusicOnline){a.music.action(a,cmd,owner);return;}
    if(cmd==ShowDevices){a.toggleGroup(int(Kind::System),owner);return;}
    if((cmd>=ShowCard && cmd<ShowCard+3)||cmd==ShowWeather||cmd==ShowMusic){
        a.toggleGroup(cmd==ShowWeather?3:cmd==ShowMusic?4:cmd-ShowCard,owner);
        return;
    }
    if(cmd==AddItem||cmd==EditItem||cmd==RemoveItem){
        auto& card=id==2?*this:a.cards[2];
        task=card.commitOtherEntries(task);
        if(!owner)owner=card.hwnd;
        if(cmd!=AddItem && (task<0||task>=int(s.tasks.size())))return;
        if(cmd==AddItem&&s.tasks.size()>=128){a.warn(L"已达 128 条，请先删除已完成的事项。");return;}
        if(cmd!=RemoveItem){
            card.beginEntry(cmd==EditItem?task:-1,owner);
            return;
        }
        if(card.edit)return;
        a.modal=true;
        const auto query=L"删除这条提醒事项？\n\n"+s.tasks[task].text;
        if(MessageBoxW(owner,query.c_str(),L"LumaTiles",MB_YESNO|MB_DEFBUTTON2|MB_ICONQUESTION)==IDYES){
            s.tasks.erase(s.tasks.begin()+task);
            for(auto& c:a.cards)if(c.id==2){c.view.effects.clear();c.page(0);}
        }
        a.modal=false;
        card.view.hovered=None;card.over=false;card.page(0);
        a.save();return;
    }
    if(cmd>=Ink&&cmd<=Ink+2)s.inkMode=cmd-Ink;
    else if(cmd>=Size&&cmd<=Size+2){a.setZoom(zoomPresets[cmd-Size]);return;}
    else if(cmd==Lock)s.locked=!s.locked;
    else return;
    a.refreshAll(false);a.save();
}
namespace {
void add(HMENU menu,UINT cmd,const wchar_t* title,bool checked=false){
    AppendMenuW(menu,MF_STRING|(checked?MF_CHECKED:0),cmd,title);
}
HMENU sub(HMENU parent,const wchar_t* title){
    HMENU child=CreatePopupMenu();AppendMenuW(parent,MF_POPUP,UINT_PTR(child),title);return child;
}
void split(HMENU menu){AppendMenuW(menu,MF_SEPARATOR,0,nullptr);}
}
void App::addMaterialMenu(HMENU parent)const{
    add(parent,OpenMaterial,L"调节统一材质…(&M)");
}
void App::addMenu(HMENU parent){
    if(!awake)return;
    add(parent,EditDesktop,L"编辑桌面小组件…(&E)");
    auto m=sub(parent,L"桌面小组件(&G)");
    auto& s=state;
    add(m,ShowCard,L"时钟(&1)",shown(0));
    add(m,ShowCard+1,(std::wstring(displayTitle(1,L"日历与提醒事项"))+L"(&2)").c_str(),shown(1));
    add(m,ShowWeather,L"多城市天气(&3)",shown(3));
    if(cards.size()>5)add(m,ShowDevices,(std::wstring(displayTitle(5,L"系统状态与电池"))+L"(&4)").c_str(),shown(5));
    add(m,ShowMusic,L"网易云音乐(&5)",shown(4));
    for(auto kind:{Kind::Shelf,Kind::Photos,Kind::Note})
        add(m,ShowShelf+int(kind)-int(Kind::Shelf),labels[int(kind)],shown(state.indexOf(kind)));
    const bool any=s.anyVisible();
    split(m);
    if(any&&!s.desktopHidden)add(m,Show,L"临时置前");
    if(any||s.desktopHidden)add(m,ToggleAll,s.desktopHidden?L"恢复显示(&A)":L"暂时隐藏(&A)");
    if(!undoLayouts.empty())add(m,UndoLayout,L"撤销布局更改");
    auto ink=sub(m,L"文字颜色");
    add(ink,Ink,L"自动",s.inkMode==0);add(ink,Ink+1,L"深色",s.inkMode==1);add(ink,Ink+2,L"浅色",s.inkMode==2);
    auto zoom=sub(m,(L"显示大小（"+std::to_wstring(s.zoom)+L"%）").c_str());
    constexpr const wchar_t* sizes[]={L"小",L"标准",L"大"};
    for(int i=0;i<int(zoomPresets.size());++i){
        const auto title=sizes[i]+std::wstring(L"  ")+std::to_wstring(zoomPresets[i])+L"%";
        add(zoom,Size+i,title.c_str(),s.zoom==zoomPresets[i]);
    }
    add(m,Lock,L"锁定位置",s.locked);
    add(m,Reset,L"恢复默认布局");
}
bool App::handle(int action){
    if(!awake || modal)return false;
    if(action==EditDesktop){beginEditing();return true;}
    if(action==UndoLayout){undoLayout();return true;}
    if(action>=ShowShelf&&action<=ShowNote){cards[0].command(action);return true;}
    if((action>=ShowCard && action<=ShowWeather)||action==ShowMusic||action==ShowDevices||(action>=Ink && action<=Ink+2)||(action>=Size && action<=Size+2)){
        cards[0].command(action);return true;
    }
    return false;
}
void App::settingsCommand(int action,HWND owner){
    if(!awake || modal || locked || !IsWindow(owner))return;
    if(action==ChooseCity||action==ClearCity){
        const int selected=activeCard(int(Kind::Weather));
        if(selected<int(cards.size()))cards[selected].weather.command(*this,action,owner);
        return;
    }
    cards[0].command(action,-1,owner);
}
void Card::menu(POINT p,int task){
    auto& a=*app;
    if(a.modal||held)return;
    if(id==2)task=commitOtherEntries(task);
    a.modal=true;
    auto& s=a.state;
    HMENU m=CreatePopupMenu();
    if(id==2){
        if(task>=0&&task<int(s.tasks.size())){
            add(m,EditItem,L"编辑提醒事项…");add(m,RemoveItem,L"删除这条提醒…");
        }
        add(m,AddItem,L"添加提醒事项…");
    }else if(id==0&&s.stacked(index))add(m,ToggleDisplay,L"切换到下一页");
    else if(id==1)add(m,Today,L"回到本月");
    else if(id==4){
        add(m,MusicOptions,L"歌词选项…");
        add(m,MusicOnline,L"在线匹配歌词",s.musicOnline);
    }else if(id==3){
        if(!city().empty())
            AppendMenuW(m,MF_STRING|(view.weather.loading?MF_GRAYED:0),UpdateWeather,L"刷新天气");
        add(m,WeatherInfo,L"天气数据 · Open-Meteo");
    }
    if(GetMenuItemCount(m)>0)split(m);
    if(id==3)add(m,WeatherSettings,L"天气设置…(&S)");
    else add(m,OpenSettings,L"LumaTiles 设置…(&S)");
    if(resizable(view.kind))add(m,ChangeWidth,wideFlag()?L"切换为 1 × 1":L"切换为 1 × 2");
    add(m,HideCard,L"隐藏此组件");
    if(id<cardCount&&(id!=3||view.weather.valid)&&(id!=0||s.stacked(index)||view.countdown))add(m,Focus,L"键盘操作");
    a.addMaterialMenu(m);
    a.addMenu(m);
    add(m,Refresh,L"刷新壁纸");
    split(m);add(m,7,L"退出 LumaTiles");
    if(!keyMode)returnFocus=GetForegroundWindow();
    SetForegroundWindow(hwnd);
    // Keep native keyboard navigation and outside-click dismissal. Choose
    // the opening direction from the actual click and the available work area.
    const auto area=info.rcWork;
    const auto dpi=GetDpiForWindow(hwnd);
    const bool above=area.bottom-p.y< MulDiv(379,dpi,96)&&p.y-area.top>area.bottom-p.y;
    const bool left=area.right-p.x<MulDiv(240,dpi,96)&&p.x-area.left>area.right-p.x;
    const UINT align=(above?TPM_BOTTOMALIGN:TPM_TOPALIGN)|(left?TPM_RIGHTALIGN:TPM_LEFTALIGN);
    const UINT motion=a.reduced||a.contrast?TPM_NOANIMATION:
        (above?TPM_VERNEGANIMATION:TPM_VERPOSANIMATION)|(left?TPM_HORNEGANIMATION:TPM_HORPOSANIMATION);
    int selected=TrackPopupMenuEx(m,TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_NONOTIFY|align|motion,p.x,p.y,hwnd,nullptr);
    PostMessageW(hwnd,WM_NULL,0,0);
    DestroyMenu(m);a.modal=false;
    over=false;view.hovered=None;dirty=true;
    if(selected==Today)activate(Today);
    else if(selected==7)PostMessageW(a.dock,WM_CLOSE,0,0);
    else if(selected)command(selected,task);
    if(selected==OpenSettings||selected==WeatherSettings||selected==OpenMaterial||selected==EditDesktop)returnFocus=nullptr;
    else if(!keyMode&&!edit)restoreFocus();
}
void Card::restoreFocus(){
    DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);
    if(pid==GetCurrentProcessId() && IsWindow(returnFocus) && !IsIconic(returnFocus))
        SetForegroundWindow(returnFocus);
    returnFocus=nullptr;
}
} // namespace widgets

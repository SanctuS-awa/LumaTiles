#include "App.h"
namespace widgets {
void Card::command(int cmd,int task,HWND owner){
    auto& a=*app;auto& s=a.state;
    if(a.modal)return;
    if(cmd>=20 && cmd<=22){PostMessageW(a.dock,WM_COMMAND,cmd,0);return;}
    if(cmd==OpenSettings||cmd==OpenMaterial){PostMessageW(a.dock,WM_COMMAND,cmd,0);return;}
    if(cmd==Show){a.raise(owner);return;}
    if(cmd==Reset){
        s.slots={};s.doubleWidth=defaultWidths;s.zoom=100;s.locked=false;
        a.save();a.raise(owner);return;
    }
    if(cmd==Refresh){PostMessageW(a.dock,WM_COMMAND,8,0);return;}
    if(cmd==ToggleAll){
        const bool any=std::any_of(s.slots.begin(),s.slots.end(),[](auto& v){return v.visible;});
        for(auto& v:s.slots)v.visible=!any;
        a.refreshAll(false);a.save();return;
    }
    if(cmd==Focus){
        SetForegroundWindow(hwnd);SetFocus(hwnd);keyMode=true;
        view.focus=id==0?ToggleClock:id==1?Today:id==3?WeatherCity:
            id==4?(view.music.track.canToggle?MusicPlay:MusicLyrics):Add;
        dirty=true;return;
    }
    if(cmd==ToggleDisplay){s.digital=!s.digital;a.clock();a.cards[0].dirty=true;a.save();return;}
    if(cmd>=ChooseCity && cmd<=WeatherInfo){a.weather.command(a,cmd,owner);return;}
    if(cmd==MusicOptions||cmd==MusicOnline){a.music.action(a,cmd,owner);return;}
    if((cmd>=ShowCard && cmd<ShowCard+3)||cmd==ShowWeather||cmd==ShowMusic){
        int k=cmd==ShowWeather?3:cmd==ShowMusic?4:cmd-ShowCard;
        auto& slot=s.slots[k];
        slot.visible=!slot.visible;
        a.refreshAll(false);
        if(slot.visible && a.raised)SetWindowPos(a.cards[k].hwnd,owner,0,0,0,0,stackFlags|SWP_SHOWWINDOW);
        a.save();return;
    }
    if(cmd==AddItem||cmd==EditItem||cmd==RemoveItem){
        auto& card=a.cards[2];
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
            card.view.effects.clear();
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
    auto m=sub(parent,L"桌面小组件(&G)");
    auto& s=state;
    for(int i=0;i<cardCount;i++){
        auto title=std::wstring(labels[i])+L"(&"+std::to_wstring(i+1)+L")";
        add(m,showCommand(i),title.c_str(),s.slots[i].visible);
    }
    const bool any=std::any_of(s.slots.begin(),s.slots.end(),[](auto& v){return v.visible;});
    split(m);
    if(any)add(m,Show,L"临时显示在前台");
    add(m,ToggleAll,any?L"全部隐藏(&A)":L"全部显示(&A)");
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
    if((action>=ShowCard && action<=ShowWeather)||action==ShowMusic||(action>=Ink && action<=Ink+2)||(action>=Size && action<=Size+2)){
        cards[0].command(action);return true;
    }
    return false;
}
void App::settingsCommand(int action,HWND owner){
    if(!awake || modal || locked || !IsWindow(owner))return;
    cards[0].command(action,-1,owner);
}
void Card::menu(POINT p,int task){
    auto& a=*app;
    if(a.modal||held)return;
    a.modal=true;
    auto& s=a.state;
    HMENU m=CreatePopupMenu();
    if(id==2){
        if(task>=0&&task<int(s.tasks.size())){
            add(m,EditItem,L"编辑提醒事项…");add(m,RemoveItem,L"删除这条提醒…");
        }
        add(m,AddItem,L"添加提醒事项…");
    }else if(id==0)add(m,ToggleDisplay,s.digital?L"切换为表盘":L"切换为数字时钟");
    else if(id==1)add(m,Today,L"回到本月");
    else if(id==4){
        add(m,MusicOptions,L"歌词选项…");
        add(m,MusicOnline,L"在线匹配歌词",s.musicOnline);
    }else if(id==3){
        add(m,ChooseCity,s.city.empty()?L"选择城市…":L"更换城市…");
        if(!s.city.empty()){
            AppendMenuW(m,MF_STRING|(view.weather.loading?MF_GRAYED:0),UpdateWeather,L"刷新天气");
            add(m,ClearCity,L"清除城市");
        }
        add(m,WeatherInfo,L"天气数据 · Open-Meteo");
    }
    split(m);
    add(m,OpenSettings,L"LumaTiles 设置…(&S)");
    add(m,showCommand(id),L"隐藏此组件");add(m,Focus,L"键盘操作");
    a.addMaterialMenu(m);
    a.addMenu(m);
    add(m,Refresh,L"刷新壁纸");
    split(m);add(m,7,L"退出 LumaTiles");
    if(!keyMode)returnFocus=GetForegroundWindow();
    SetForegroundWindow(hwnd);
    int selected=TrackPopupMenuEx(m,TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_NONOTIFY,p.x,p.y,hwnd,nullptr);
    PostMessageW(hwnd,WM_NULL,0,0);
    DestroyMenu(m);a.modal=false;
    over=false;view.hovered=None;dirty=true;
    if(selected==Today)activate(Today);
    else if(selected==7)PostMessageW(a.dock,WM_CLOSE,0,0);
    else if(selected)command(selected,task);
    if(selected==OpenSettings||selected==OpenMaterial)returnFocus=nullptr;
    else if(!keyMode&&!edit)restoreFocus();
}
void Card::restoreFocus(){
    DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);
    if(pid==GetCurrentProcessId() && IsWindow(returnFocus) && !IsIconic(returnFocus))
        SetForegroundWindow(returnFocus);
    returnFocus=nullptr;
}
} // namespace widgets

#include "Dock.h"
#include <windowsx.h>
#include <filesystem>
#include <algorithm>

namespace dock {
void App::trayIcon(){
    tray.hWnd=window;tray.uID=1;
    tray.uFlags=NIF_ICON|NIF_MESSAGE|NIF_TIP|NIF_SHOWTIP;
    tray.uCallbackMessage=trayEvent;
    HICON trayImage{};
    if(FAILED(LoadIconMetric(instance,MAKEINTRESOURCEW(101),LIM_SMALL,&trayImage)))trayImage=nullptr;
    tray.hIcon=trayImage?trayImage:LoadIconW(instance,MAKEINTRESOURCEW(101));
    wcscpy_s(tray.szTip,L"LumaTiles · 单击打开设置，右键查看快捷操作");
    tray.uVersion=0;
    if(Shell_NotifyIconW(NIM_ADD,&tray)||Shell_NotifyIconW(NIM_MODIFY,&tray)){
        KillTimer(window,retryTray);
        tray.uVersion=NOTIFYICON_VERSION_4;
        trayV4=Shell_NotifyIconW(NIM_SETVERSION,&tray)!=FALSE;
    }else SetTimer(window,retryTray,5000,nullptr);
    // The shell copies NIF_ICON. Only LoadIconMetric returns an owned handle.
    tray.hIcon=nullptr;
    if(trayImage)DestroyIcon(trayImage);
}
void App::notify(const wchar_t* message,bool sound){
    auto info=tray;
    info.uFlags=NIF_INFO;info.dwInfoFlags=NIIF_INFO|(sound?0:NIIF_NOSOUND);
    wcscpy_s(info.szInfoTitle,L"LumaTiles");
    wcsncpy_s(info.szInfo,message,_TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY,&info);
}
std::wstring App::title(int i) const {
    if(i==layout.gearIndex()&&i>=count())return L"统一设置";
    if(i<0||i>=count())return L"添加应用";
    const auto& path=config.paths[i];
    auto it=artwork.find(path);
    return it==artwork.end()?std::filesystem::path(path).stem().wstring():it->second.title;
}
void App::hideTip(){
    KillTimer(window,hint);
    if(tip && IsWindowVisible(tip)){
        TOOLINFOW ti{sizeof(ti)};ti.hwnd=window;ti.uId=1;
        SendMessageW(tip,TTM_TRACKACTIVATE,FALSE,LPARAM(&ti));
    }
}
void App::showTip(){
    KillTimer(window,hint);
    if(busy()||hot<0||(!count()&&hot!=layout.gearIndex())||blocked())return;
    POINT cursor{};GetCursorPos(&cursor);
    if(WindowFromPoint(cursor)!=window)return;
    tipText=title(hot);
    TOOLINFOW ti{sizeof(ti)};ti.hwnd=window;ti.uId=1;
    ti.uFlags=TTF_TRACK|TTF_ABSOLUTE;ti.lpszText=tipText.data();
    if(!tip){
        tip=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_TOPMOST|WS_EX_NOACTIVATE,TOOLTIPS_CLASSW,nullptr,
            WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,0,0,0,0,window,nullptr,instance,nullptr);
        if(!tip)return;
        SendMessageW(tip,TTM_ADDTOOLW,0,LPARAM(&ti));
        SendMessageW(tip,TTM_SETMAXTIPWIDTH,0,layout.px(260));
    }
    SendMessageW(tip,TTM_UPDATETIPTEXTW,0,LPARAM(&ti));
    POINT pos{long(layout.buttonX(hot)),long(pose.y)};ClientToScreen(window,&pos);
    const auto& r=display.rcWork;
    const LONG offset=long(34*layout.scale)+layout.px(8);
    auto align=[&](LONG w,LONG h){
        LONG x=std::clamp(pos.x-w/2,r.left,std::max(r.left,r.right-w));
        LONG y=pos.y-offset-h<r.top?pos.y+offset:pos.y-offset-h;
        SendMessageW(tip,TTM_TRACKPOSITION,0,MAKELPARAM(x,y));
    };
    align(layout.px(72),layout.px(23));
    SendMessageW(tip,TTM_TRACKACTIVATE,TRUE,LPARAM(&ti));
    RECT rect{};
    if(GetWindowRect(tip,&rect))align(rect.right-rect.left,rect.bottom-rect.top);
}
void App::add(Paths paths,int where){
    if(blocked()||gesture||paths.empty())return;
    auto& pins=config.paths;
    bool invalid=false,limit=false;
    int added=0;
    where=std::clamp(where,0,count());
    for(const auto& path:paths){
        if(std::any_of(pins.begin(),pins.end(),[&](const auto& v){return !_wcsicmp(v.c_str(),path.c_str());}))continue;
        if(count()>=MaxPins){limit=true;break;}
        if(!valid(path)){invalid=true;continue;}
        pins.insert(pins.begin()+where+added,path);
        ++added;
    }
    if(added){
        entries.assign(count(),Entry{});
        for(int i=0;i<count();i++)entries[i].x.x=float(i);
        changed();arranged();
        if(!isolated&&!config.hidden)reveal();
    }
    if(limit)notify(L"一条 Dock 最多固定 24 个应用。请先移除不常用的项目。");
    else if(invalid)notify(L"已跳过无法识别的项目。请添加可用的 EXE、应用快捷方式或已安装的应用。");
    else if(!added)notify(L"这些应用已经在 Dock 上。");
}
void App::remove(int i){
    if(i<0||i>=count())return;
    config.paths.erase(config.paths.begin()+i);
    entries.erase(entries.begin()+i);
    for(int j=0;j<count();j++)entries[j].x={float(j),0};
    changed();arranged();
}
void App::open(int index){
    if(blocked()||modal)return;
    if(!count()){choose(true);return;}
    if(index<0||index>=count())return;
    hideTip();
    const auto path=config.paths[index];
    if(!launch(window,path))
        notify(L"无法打开应用。请检查原文件或快捷方式是否可用，或右键移除后重新添加。");
}
void App::choose(bool installed, HWND owner){
    if(modal||blocked())return;
    modal=true;syncEdge();hideTip();
    auto paths=pick(owner?owner:window,installed);
    modal=false;syncEdge();
    add(std::move(paths),count());
}
void App::anchor(luma::edge::Surface::Side edgeSide){
    using S=luma::edge::Surface;
    if(edgeSide==S::Bottom)config.monitor.clear();
    config.x=edgeSide==S::Left?0.:edgeSide==S::Right?1.:.5;
    config.y=edgeSide==S::Top?0.:edgeSide==S::Bottom?1.:.5;
    side=edgeSide;
    manual=layer;
    changed();place(true);
}
void App::showSettings(){
    if(modal||desk.modal||power.paused())return;
    cancel();
    if(!panel.show())notify(L"无法打开设置窗口。");
}
void App::menu(POINT p,int index,bool fromTray){
    if(modal || gesture)return;
    hideTip();
    modal=true;syncEdge();
    const bool item=index>=0 && index<count();
    HMENU popup=CreatePopupMenu(),sizes=CreatePopupMenu();
    auto line=[&]{AppendMenuW(popup,MF_SEPARATOR,0,nullptr);};
    auto option=[&](UINT command,const wchar_t* text){AppendMenuW(popup,MF_STRING,command,text);};
    if(item){
        auto name=title(index);
        for(size_t at=0;(at=name.find(L'&',at))!=name.npos;at+=2)name.insert(at,L"&");
        option(1,(L"打开  "+name).c_str());
        option(2,L"从 Dock 移除(&R)");
        SetMenuDefaultItem(popup,1,FALSE);
        line();
    }
    option(100,L"LumaTiles 设置…(&P)");
    if(config.hidden)option(9,L"显示程序坞(&D)");
    else option(101,L"隐藏程序坞(&H)");
    option(4,L"添加应用…(&A)");
    option(3,L"浏览文件…(&I)");
    line();
    const wchar_t* measurements[]={L"紧凑(&1)",L"标准(&2)",L"大号(&3)"};
    for(int i=0;i<3;i++){
        AppendMenuW(sizes,MF_STRING,10+i,measurements[i]);
    }
    if(!config.iconScale)CheckMenuRadioItem(sizes,10,12,10+config.size,MF_BYCOMMAND);
    AppendMenuW(popup,MF_POPUP,UINT_PTR(sizes),L"尺寸(&S)");
    desk.addMaterialMenu(popup);
    desk.addMenu(popup);
    option(8,L"刷新壁纸(&W)");
    option(5,L"回到底部居中(&B)");
    if(!config.hidden)option(6,L"键盘操作(&K)");
    line();
    option(7,L"退出 LumaTiles(&X)");
    HWND before=GetForegroundWindow();
    // A hidden Dock cannot reliably take foreground ownership of a tray
    // menu. Give the menu its own transparent, transient activation target.
    struct MenuHost {
        HWND hwnd{};
        ~MenuHost(){if(hwnd)DestroyWindow(hwnd);}
    } host;
    if(fromTray && (!IsWindowVisible(window)||IsIconic(window))){
        host.hwnd=CreateWindowExW(WS_EX_LAYERED|WS_EX_TOOLWINDOW,L"STATIC",L"",WS_POPUP,
                                  p.x,p.y,1,1,nullptr,nullptr,instance,nullptr);
        if(host.hwnd){
            SetLayeredWindowAttributes(host.hwnd,0,0,LWA_ALPHA);
            ShowWindow(host.hwnd,SW_SHOWNOACTIVATE);
        }
    }
    HWND owner=host.hwnd?host.hwnd:window;
    SetForegroundWindow(owner);
    const UINT cmd=TrackPopupMenuEx(popup,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON,
                                    p.x,p.y,owner,nullptr);
    DestroyMenu(popup);
    PostMessageW(owner,WM_NULL,0,0);
    modal=false;
    if(keys)keyboard(false);
    syncEdge();
    if(cmd==6 && !blocked() && !config.hidden){keyReturn=before;reveal();keyboard(true);return;}
    if(cmd==widgets::OpenMaterial){showSettings();panel.focusMaterial();return;}
    if(cmd==100){showSettings();return;}
    if(before && before!=owner && GetForegroundWindow()==owner)SetForegroundWindow(before);
    if(cmd==7){closing=true;return;}
    if(cmd==9){setHidden(false);return;}
    if(cmd==101){setHidden(true);return;}
    if(blocked())return;
    if(desk.handle(int(cmd)))return;
    if(cmd==1)open(index);
    if(cmd==2)remove(index);
    if(cmd==3||cmd==4)choose(cmd==4);
    if(cmd==8)refreshWallpaper(true);
    if(cmd==5)anchor(luma::edge::Surface::Bottom);
    if(cmd>=10 && cmd<=12){config.iconScale=0;config.size=int(cmd)-10;changed();place();}
    if(cmd>=20 && cmd<=22)selectMaterial(int(cmd)-20);
}
}

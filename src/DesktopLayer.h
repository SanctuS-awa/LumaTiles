#pragma once
#include <windows.h>

namespace luma::desktop {
// Show Desktop can bring Explorer's desktop window in front of every
// normal window without minimizing any popup. A permanent HWND_BOTTOM
// therefore puts glass behind the wallpaper.
inline HWND host(){
    const auto shell=GetShellWindow();
    if(!shell)return nullptr;
    if(FindWindowExW(shell,nullptr,L"SHELLDLL_DefView",nullptr))return shell;
    DWORD pid{};GetWindowThreadProcessId(shell,&pid);
    HWND w=nullptr;
    while((w=FindWindowExW(nullptr,w,L"WorkerW",nullptr))){
        DWORD owner{};GetWindowThreadProcessId(w,&owner);
        if(owner==pid&&IsWindowVisible(w)&&FindWindowExW(w,nullptr,L"SHELLDLL_DefView",nullptr))return w;
    }
    return shell;
}
inline bool foreground(HWND desktop,HWND active){
    return desktop&&active&&(active==desktop||active==GetShellWindow());
}
inline HWND insertAfter(HWND desktop){
    if(!desktop||!IsWindowVisible(desktop))return HWND_BOTTOM;
    HWND above=GetWindow(desktop,GW_HWNDPREV);
    // Skip our own glass group, including hidden pages. Never inherit
    // another window's topmost band or lift glass above a normal app.
    for(int n=0;above&&n<64;++n){
        if(GetWindowLongPtrW(above,GWL_EXSTYLE)&WS_EX_TOPMOST)return HWND_TOP;
        DWORD pid{};GetWindowThreadProcessId(above,&pid);
        if(pid!=GetCurrentProcessId())break;
        wchar_t name[64]{};
        GetClassNameW(above,name,64);
        if(lstrcmpW(name,L"LumaWidgets.Card")&&lstrcmpW(name,L"LumaDock.Window"))break;
        above=GetWindow(above,GW_HWNDPREV);
    }
    return above?above:HWND_TOP;
}
inline HWND anchor(){return insertAfter(host());}
}

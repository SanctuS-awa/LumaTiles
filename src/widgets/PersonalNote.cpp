#include "App.h"
#include "../DesktopLayer.h"
#include <commctrl.h>
#include <windowsx.h>

namespace widgets {
namespace {
// Native multiline EDIT owns IME, wrapping, selection, clipboard and undo.
// Mirror the editor's visible line ranges to DirectWrite on the glass.
LRESULT CALLBACK noteProc(HWND child,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR ref){
    auto& c=*reinterpret_cast<Card*>(ref);
    switch(msg){
    case WM_ERASEBKGND:return 1;
    case WM_PAINT:{PAINTSTRUCT ps{};BeginPaint(child,&ps);EndPaint(child,&ps);return 0;}
    case WM_PRINTCLIENT:return 0;
    case WM_IME_STARTCOMPOSITION:c.composing=true;break;
    case WM_IME_ENDCOMPOSITION:c.composing=false;break;
    case WM_KEYDOWN:
        if(!c.composing){
            const bool ctrl=GetKeyState(VK_CONTROL)<0;
            if(wp==VK_ESCAPE||(ctrl&&wp==VK_RETURN)){
                PostMessageW(c.hwnd,endEntry,wp==VK_RETURN,LPARAM(child));
                return 0;
            }
            if(ctrl&&wp=='A'){SendMessageW(child,EM_SETSEL,0,-1);return 0;}
        }
        break;
    case WM_CHAR:
        if(wp==VK_ESCAPE||wp==1||wp==10||(wp==VK_RETURN&&GetKeyState(VK_CONTROL)<0))return 0;
        break;
    case WM_KILLFOCUS:PostMessageW(c.hwnd,endEntry,2,LPARAM(child));break;
    }
    const auto result=DefSubclassProc(child,msg,wp,lp);
    if(c.edit!=child)return result;
    if(msg==WM_SETFOCUS)HideCaret(child);
    if(msg==WM_SETFOCUS||msg==WM_SETTEXT||msg==WM_KEYUP||msg==WM_KEYDOWN||msg==WM_CHAR||msg==EM_SETSEL||
       msg==WM_IME_COMPOSITION||msg==WM_IME_ENDCOMPOSITION||msg==WM_LBUTTONUP||
       msg==WM_LBUTTONDOWN||msg==WM_LBUTTONDBLCLK||msg==WM_MOUSEWHEEL||msg==WM_VSCROLL||
       msg==WM_PASTE||msg==WM_CUT||msg==WM_UNDO||(msg==WM_MOUSEMOVE&&(wp&MK_LBUTTON)))
        c.readNote();
    return result;
}
}

void Card::beginNote(){
    if(edit){SetForegroundWindow(hwnd);SetFocus(edit);return;}
    if(app->locked||app->editing||monitor==app->fullscreen)return;
    if(!returnFocus&&GetForegroundWindow()!=hwnd)returnFocus=GetForegroundWindow();
    edit=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|ES_MULTILINE|ES_WANTRETURN|ES_AUTOVSCROLL|ES_NOHIDESEL,
        0,0,1,1,hwnd,HMENU(101),GetModuleHandleW(nullptr),nullptr);
    if(!edit||!SetWindowSubclass(edit,noteProc,1,DWORD_PTR(this))){
        if(edit)DestroyWindow(edit);
        edit=nullptr;
        app->warn(L"无法打开便签编辑。");return;
    }
    keyMode=false;over=false;
    view.focus=view.pressed=view.hovered=None;
    view.entry.active=true;
    layoutNote();
    SendMessageW(edit,EM_SETLIMITTEXT,personal::noteLimit,0);
    SetWindowTextW(edit,app->personal.note.c_str());
    SetWindowPos(hwnd,HWND_TOP,0,0,0,0,stackFlags|SWP_SHOWWINDOW);
    ShowWindow(edit,SW_SHOWNA);
    SetForegroundWindow(hwnd);
    SetFocus(edit);
    POINT p=grab;ScreenToClient(edit,&p);
    const auto hit=SendMessageW(edit,EM_CHARFROMPOS,0,MAKELPARAM(p.x,p.y));
    const int at=hit<0?GetWindowTextLengthW(edit):LOWORD(hit);
    SendMessageW(edit,EM_SETSEL,at,at);
    SendMessageW(edit,EM_SCROLLCARET,0,0);
    readNote();
}
void Card::layoutNote(){
    if(!edit)return;
    auto at=[&](float n){return px(layout.scale*n);};
    HFONT next=CreateFontW(-at(14),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
    SendMessageW(edit,WM_SETFONT,WPARAM(next),FALSE);
    if(editFont)DeleteObject(editFont);
    editFont=next;
    SendMessageW(edit,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,0);
    HDC dc=GetDC(edit);
    auto previous=SelectObject(dc,next);
    TEXTMETRICW metrics{};GetTextMetricsW(dc,&metrics);
    SelectObject(dc,previous);ReleaseDC(edit,dc);
    view.personal.lineHeight=metrics.tmHeight>0?metrics.tmHeight/layout.scale:20.f;
    SetWindowPos(edit,nullptr,layout.pad+at(17),layout.pad+at(43),
        at(view.wideCard?316.f:134.f),at(108),SWP_NOACTIVATE|SWP_NOZORDER);
    readNote();
}

void Card::readNote(){
    if(!edit)return;
    auto& e=view.entry;
    auto& v=view.personal;
    wchar_t text[personal::noteLimit+1]{};
    GetWindowTextW(edit,text,int(std::size(text)));
    e.text=text;
    auto selection=SendMessageW(edit,EM_GETSEL,0,0);
    e.first=LOWORD(selection);e.last=HIWORD(selection);
    const int first=int(SendMessageW(edit,EM_GETFIRSTVISIBLELINE,0,0));
    const int count=int(SendMessageW(edit,EM_GETLINECOUNT,0,0));
    v.lines.clear();
    for(int i=first;i<count&&i<first+10;++i){
        const int start=int(SendMessageW(edit,EM_LINEINDEX,i,0));
        if(start<0||start>int(e.text.size()))break;
        const int len=std::clamp<int>(int(SendMessageW(edit,EM_LINELENGTH,start,0)),0,int(e.text.size())-start);
        v.lines.push_back({start,len});
    }
    e.cursor=e.last;
    e.caret=true;
    const UINT blink=GetCaretBlinkTime();
    if(blink&&blink!=INFINITE)SetTimer(hwnd,caretTimer,blink,nullptr);
    dirty=true;
}

void Card::finishNote(bool accept,bool restore){
    if(!edit)return;
    // Native multiline EDIT may not send EN_CHANGE for a whole-text
    // replacement. Read the control itself before saving or losing focus.
    if(accept)readNote();
    KillTimer(hwnd,caretTimer);
    auto& saved=app->personal;
    if(accept&&saved.note!=view.entry.text){
        saved.note=view.entry.text;
        saved.saveNote(*app);
    }
    const HWND child=std::exchange(edit,nullptr);
    RemoveWindowSubclass(child,noteProc,1);
    DestroyWindow(child);
    if(editFont)DeleteObject(editFont);
    editFont=nullptr;
    view.entry={};
    view.entry.text=saved.note;
    view.personal.lines.clear();
    composing=false;view.hovered=None;over=false;dirty=true;
    if(restore)restoreFocus();
    else returnFocus=nullptr;
    if(!app->raised&&!app->preview&&IsWindow(hwnd))
        SetWindowPos(hwnd,luma::desktop::anchor(),0,0,0,0,stackFlags);
}
} // widgets

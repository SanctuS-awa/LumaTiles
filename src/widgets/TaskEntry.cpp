#include "App.h"
#include "../DesktopLayer.h"
#include "TaskLayout.h"
#include <commctrl.h>
#include <windowsx.h>
#include <algorithm>
#include <cwctype>

namespace widgets {
namespace {
std::wstring cleanEntry(std::wstring raw){
    for(auto& c:raw)if(c<32||c==0x2028||c==0x2029)c=L' ';
    const auto visible=[](wchar_t c){return c!=0x3000&&c!=0xa0&&!std::iswspace(c);};
    auto first=std::find_if(raw.begin(),raw.end(),visible);
    if(first==raw.end())return {};
    auto end=std::find_if(raw.rbegin(),raw.rend(),visible).base();
    if(!WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,&*first,int(end-first),nullptr,0,nullptr,nullptr))
        return {};
    return {first,end};
}
}

// A real child Edit handles native input, composition, selection, undo and
// clipboard operations. DirectWrite paints its contents into the same glass
// swap chain as the remaining rows. There is no separate task dialog.
void Card::layoutEntry(){
    if(view.kind==Kind::Note)return layoutNote();
    if(!edit)return;
    const TaskLayout fields(view.wideCard);
    auto at=[&](float v){return px(layout.scale*v);};
    const int height=at(25);
    SetWindowPos(edit,nullptr,layout.pad+at(fields.textLeft),layout.pad+at(fields.inputY)-height/2,
                 at(fields.inputWidth()),height,
                 SWP_NOACTIVATE|SWP_NOZORDER);
    HFONT next=CreateFontW(-at(fields.font),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
    SendMessageW(edit,WM_SETFONT,WPARAM(next),FALSE);
    if(editFont)DeleteObject(editFont);
    editFont=next;
    SendMessageW(edit,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,0);
    if(!view.entry.text.empty())readEntry();
}

int Card::commitOtherEntries(int task){
    const int count=int(app->state.tasks.size());
    for(auto& c:app->cards)if(&c!=this&&c.view.kind==Kind::Tasks&&c.edit)c.finishEntry(true,false);
    // A newly committed row is prepended to the shared list.
    return task>=0&&task<count?task+int(app->state.tasks.size())-count:task;
}
void Card::beginEntry(int taskIndex,HWND owner){
    if(edit){SetForegroundWindow(hwnd);SetFocus(edit);return;}
    if(app->locked||monitor==app->fullscreen)return;
    auto& state=app->state;
    if(state.desktopHidden)app->setDesktopHidden(false);
    if(app->activeCard(index)!=index){
        app->cycleStack(index,1,true);
        if(app->activeCard(index)!=index)return;
    }
    if(!state.slot(index).visible){
        app->toggleGroup(index,owner);
        if(!state.slot(index).visible)return;
    }
    if(owner&&owner!=hwnd)returnFocus=owner;
    else if(!returnFocus&&GetForegroundWindow()!=hwnd)returnFocus=GetForegroundWindow();
    edit=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|ES_AUTOHSCROLL|ES_NOHIDESEL,0,0,1,1,hwnd,HMENU(100),
                         GetModuleHandleW(nullptr),nullptr);
    if(!edit||!SetWindowSubclass(edit,editProc,1,DWORD_PTR(this))){
        if(edit)DestroyWindow(edit);
        edit=nullptr;
        app->warn(L"无法打开待办输入行。");
        return;
    }
    keyMode=false;
    view.focus=view.pressed=view.hovered=None;
    over=false;
    view.entry.active=true;
    view.entry.task=taskIndex;
    layoutEntry();
    SendMessageW(edit,EM_SETLIMITTEXT,120,0);
    if(taskIndex>=0)SetWindowTextW(edit,state.tasks[taskIndex].text.c_str());
    else if(!taskDraft.empty())SetWindowTextW(edit,taskDraft.c_str());
    SetWindowPos(hwnd,HWND_TOP,0,0,0,0,stackFlags|SWP_SHOWWINDOW);
    ShowWindow(edit,SW_SHOWNA);
    SetForegroundWindow(hwnd);
    SetFocus(edit);
    SendMessageW(edit,EM_SETSEL,taskIndex<0?WPARAM(taskDraft.size()):0,-1);
    readEntry();
}

void Card::readEntry(){
    if(view.kind==Kind::Note)return readNote();
    if(!edit)return;
    auto& e=view.entry;
    wchar_t text[121]{};
    GetWindowTextW(edit,text,121);
    e.text=text;
    e.valid=!cleanEntry(e.text).empty();
    const DWORD range=DWORD(SendMessageW(edit,EM_GETSEL,0,0));
    e.first=LOWORD(range);e.last=HIWORD(range);
    e.cursor=e.last;
    POINT caret{};
    if(e.first!=e.last && GetCaretPos(&caret)){
        const auto startPos=SendMessageW(edit,EM_POSFROMCHAR,e.first,0);
        if(startPos!=-1&&std::abs(GET_X_LPARAM(startPos)-caret.x)<2)e.cursor=e.first;
    }
    e.scroll=0;
    if(!e.text.empty()){
        auto start=SendMessageW(edit,EM_CHARFROMPOS,0,0);
        if(start!=-1)e.scroll=std::min<int>(LOWORD(start),int(e.text.size()));
    }
    e.caret=true;
    const UINT blink=GetCaretBlinkTime();
    if(blink&&blink!=INFINITE)SetTimer(hwnd,caretTimer,blink,nullptr);
    dirty=true;
}

void Card::finishEntry(bool accept,bool restore){
    if(view.kind==Kind::Note)return finishNote(accept,restore);
    if(!edit)return;
    const int editId=view.entry.task;
    auto text=cleanEntry(view.entry.text);
    if(accept&&text.empty()&&restore){SetFocus(edit);return;}
    KillTimer(hwnd,caretTimer);
    const HWND child=edit;
    edit=nullptr;
    RemoveWindowSubclass(child,editProc,1);
    DestroyWindow(child);
    if(editFont)DeleteObject(editFont);
    editFont=nullptr;
    if(editId<0){
        if(accept)taskDraft.clear();
        else taskDraft=std::move(view.entry.text);
    }
    view.entry={};composing=false;
    view.hovered=None;over=false;
    if(accept&&!text.empty()){
        auto& list=app->state.tasks;
        if(editId>=0&&editId<int(list.size()))list[editId].text=std::move(text);
        else if(editId<0&&list.size()<128){
            list.insert(list.begin(),Task{std::move(text)});
            for(auto& c:app->cards)if(c.id==2){
                c.view.firstTask=0;
                c.view.effects.clear();
                c.view.hovered=None;
            }
        }
        app->save();
    }
    dirty=true;
    if(restore)restoreFocus();
    else returnFocus=nullptr;
    if(!app->raised&&!app->preview&&IsWindow(hwnd))
        SetWindowPos(hwnd,luma::desktop::anchor(),0,0,0,0,stackFlags);
}

LRESULT CALLBACK Card::editProc(HWND child,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data){
    auto& c=*reinterpret_cast<Card*>(data);
    switch(msg){
    case WM_ERASEBKGND:return 1;
    case WM_PAINT:{PAINTSTRUCT ps{};BeginPaint(child,&ps);EndPaint(child,&ps);return 0;}
    case WM_PRINTCLIENT:return 0;
    case WM_IME_STARTCOMPOSITION:c.composing=true;break;
    case WM_IME_ENDCOMPOSITION:c.composing=false;break;
    case WM_KEYDOWN:
        if(!c.composing&&(wp==VK_ESCAPE||wp==VK_RETURN)){
            PostMessageW(c.hwnd,endEntry,wp==VK_RETURN,LPARAM(child));return 0;
        }
        if(wp=='A'&&(GetKeyState(VK_CONTROL)&0x8000)){
            SendMessageW(child,EM_SETSEL,0,-1);return 0;
        }
        break;
    case WM_CHAR:
        if(wp==VK_RETURN||wp==VK_ESCAPE||wp==1)return 0;
        break;
    case WM_KILLFOCUS:
        PostMessageW(c.hwnd,endEntry,2,LPARAM(child));
        break;
    }
    const auto result=DefSubclassProc(child,msg,wp,lp);
    if(c.edit!=child)return result;
    if(msg==WM_SETFOCUS)HideCaret(child);
    if(msg==WM_SETFOCUS||msg==WM_KEYUP||msg==WM_KEYDOWN||msg==WM_CHAR||msg==EM_SETSEL||
        msg==WM_IME_COMPOSITION||msg==WM_IME_ENDCOMPOSITION||msg==WM_LBUTTONUP||
        msg==WM_LBUTTONDOWN||msg==WM_LBUTTONDBLCLK||(msg==WM_MOUSEMOVE&&(wp&MK_LBUTTON))){
        c.readEntry();
    }
    return result;
}
} // namespace widgets

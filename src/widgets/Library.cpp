#include "App.h"
#include "ControlGlass.h"
#include "SettingsArt.h"
#include <windowsx.h>
#include <commctrl.h>
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <cwctype>
#include <stdexcept>
#include <utility>

namespace widgets {
namespace {
constexpr wchar_t panelClass[]=L"LumaTiles.Library";
constexpr int panelWidth=560, rows=6, profileHeight=57, rowHeight=88;
enum Control { Name=5050, Save, LayoutRow=5060, Back=5080, Forward,
               ToggleGroup=5100, PagePrev=5122, PageNext, PageCity=5128 };
struct CatalogItem {
    Kind first,second;
    PCWSTR name,detail;
};
constexpr CatalogItem catalog[]={
    {Kind::Clock,Kind::Clock,L"表盘与数字时钟",L"点按时钟或滚动切换显示方式"},
    {Kind::Calendar,Kind::Tasks,L"日历与提醒事项",L"特殊日期优先显示日历，平时有待办就显示清单"},
    {Kind::Weather,Kind::Weather,L"多城市天气",L""},
    {Kind::System,Kind::Battery,L"系统状态与电池",L"低电量或接通电源时显示电池"},
    {Kind::Music,Kind::Music,L"网易云音乐",L"显示歌词、封面和播放控制"}
};
constexpr int itemCount=int(std::size(catalog));
constexpr int weatherIndex=int(Kind::Weather);
constexpr int weatherRow=2;
static_assert(catalog[weatherRow].first==Kind::Weather);
constexpr UINT_PTR clearMessage=1;

struct Buffer {
    HDC target,dc;
    RECT box;
    HBITMAP bitmap;
    HGDIOBJ old;
    Buffer(HDC out,RECT r):target(out),dc(CreateCompatibleDC(out)),box(r),
        bitmap(CreateCompatibleBitmap(out,r.right,r.bottom)),old(SelectObject(dc,bitmap)) {
        SetBkMode(dc,TRANSPARENT);
    }
    ~Buffer(){
        BitBlt(target,0,0,box.right,box.bottom,dc,0,0,SRCCOPY);
        SelectObject(dc,old);
        DeleteObject(bitmap);
        DeleteDC(dc);
    }
};

namespace gp=Gdiplus;
gp::Color rgb(COLORREF c){return {GetRValue(c),GetGValue(c),GetBValue(c)};}
COLORREF blend(COLORREF a,COLORREF b,float t){
    auto lerp=[t](int l,int r){return BYTE(std::lround(l+(r-l)*t));};
    return RGB(lerp(GetRValue(a),GetRValue(b)),lerp(GetGValue(a),GetGValue(b)),lerp(GetBValue(a),GetBValue(b)));
}

void outline(gp::GraphicsPath& path,RECT r,float radius){
    float x=float(r.left),y=float(r.top),w=float(r.right-r.left-1),h=float(r.bottom-r.top-1);
    float d=std::min({radius*2,w,h});
    if(d>=std::min(w,h)*.78f){
        path.AddArc(x,y,d,d,180.f,90.f);
        path.AddArc(x+w-d,y,d,d,270.f,90.f);
        path.AddArc(x+w-d,y+h-d,d,d,0.f,90.f);
        path.AddArc(x,y+h-d,d,d,90.f,90.f);
    }else{
        // Same continuous curve as the settings panel and the desktop cards.
        float extent=std::min({radius*1.42f,w*.5f,h*.5f});
        auto corner=[&](float u,float v,float dx,float dy){
            auto p=[&](float i,float j){return gp::PointF(u+extent*(dx*i-dy*j),v+extent*(dy*i+dx*j));};
            constexpr float a=.273f,b=.793700526f;
            path.AddBezier(p(0,0),p(a,0),p(2*b-1,0),p(b,1-b));
            path.AddBezier(p(b,1-b),p(1,2-2*b),p(1,1-a),p(1,1));
        };
        corner(x+w-extent,y,1,0);corner(x+w,y+h-extent,0,1);
        corner(x+extent,y+h,-1,0);corner(x,y+extent,0,-1);
    }
    path.CloseFigure();
}
void capsule(HDC dc,RECT r,int radius,COLORREF fill,COLORREF line=CLR_INVALID){
    if(r.right-r.left<2||r.bottom-r.top<2)return;
    gp::Graphics g(dc);
    g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
    gp::GraphicsPath path;
    outline(path,r,float(radius));
    if(fill!=CLR_INVALID){
        gp::SolidBrush brush(rgb(fill));
        g.FillPath(&brush,&path);
    }
    if(line!=CLR_INVALID){
        gp::Pen pen(rgb(line));
        g.DrawPath(&pen,&path);
    }
}
void solid(HDC dc,RECT r,COLORREF color){
    SetDCBrushColor(dc,color);
    FillRect(dc,&r,HBRUSH(GetStockObject(DC_BRUSH)));
}
void text(HDC dc,RECT r,HFONT font,COLORREF ink,const std::wstring& str,UINT align=DT_LEFT){
    const auto old=SelectObject(dc,font);
    SetTextColor(dc,ink);
    DrawTextW(dc,str.c_str(),int(str.size()),&r,align|DT_SINGLELINE|DT_END_ELLIPSIS|DT_VCENTER|DT_NOPREFIX);
    SelectObject(dc,old);
}
bool isToggle(int id){return id>=ToggleGroup&&id<ToggleGroup+itemCount;}
bool isRow(int id){return id>=LayoutRow&&id<LayoutRow+2*rows;}
}

struct Library::Panel {

    App& app;
    HWND& window;
    ULONG_PTR token{};
    HFONT body{},bold{},captionFont{};
    HBRUSH field{};
    struct Palette {
        COLORREF canvas,card,ink,secondary,border,track,selection,accent,onAccent,red,hover;
    } c{};
    int dpi=96,offset=0,confirm=-1,material=-1,theme=0,accentIndex=0;
    RECT paneBounds{};
    bool profiles=false,dark=false,contrast=false,ready=false,opaque=false,composing=false;
    std::array<std::array<std::vector<uint32_t>,kindCount>,2> samples;
    std::unique_ptr<dock::ControlGlass> glass;
    ID3D11Device* graphicsDevice{};
    HWND hovered{};
    std::wstring notice,paintedWeather;

    Panel(Library& library,App& host):app(host),window(library.hwnd){}
    ~Panel(){
        releaseFonts();
        if(token)gp::GdiplusShutdown(token);
    }
    int dip(int value)const{return MulDiv(value,dpi,96);}
    RECT box(int x,int y,int w,int h)const{return {dip(x),dip(y),dip(x+w),dip(y+h)};}
    HWND child(int id)const{return GetDlgItem(window,id);}
    int count()const{return int(app.state.profiles.size());}
    std::wstring weatherTitle()const{
        const auto& state=app.state;
        const int index=app.activeCard(weatherIndex);
        const int group=state.stackOf(weatherIndex);
        std::wstring prefix;
        if(group>=0){
            const auto& stack=state.stacks[group];
            prefix=std::to_wstring(stack.active+1)+L" / "+std::to_wstring(stack.members.size())+L"  ·  ";
        }
        if(index>=int(app.cards.size()))return prefix;
        const auto& weather=app.cards[index].view.weather;
        if(weather.loading)return prefix+L"查询中…";
        if(!weather.error.empty())return prefix+weather.error;
        const auto& city=state.cityAt(index);
        return prefix+(city.empty()?L"尚未选择城市":city);
    }
    void releaseFonts(){
        for(auto f:{body,bold,captionFont})if(f)DeleteObject(f);
        if(field)DeleteObject(field);
        body=bold=captionFont=nullptr;field=nullptr;
    }
    void style(){
        theme=app.libraryTheme;
        accentIndex=app.libraryAccent;
        opaque=app.opaque;
        DWORD light=1,size=sizeof(light);
        RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&light,&size);
        HIGHCONTRASTW hc{sizeof(hc)};
        contrast=SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(hc),&hc,0)&&(hc.dwFlags&HCF_HIGHCONTRASTON);
        dark=!contrast && (theme?theme==2:!light);
        if(contrast){
            const auto paper=GetSysColor(COLOR_WINDOW),ink=GetSysColor(COLOR_WINDOWTEXT);
            c={paper,paper,ink,ink,ink,paper,paper,GetSysColor(COLOR_HIGHLIGHT),
               GetSysColor(COLOR_HIGHLIGHTTEXT),ink,paper};
        }else{
            if(dark){
                c={RGB(33,33,35),RGB(44,44,46),RGB(249,249,251),RGB(173,173,182),
                   RGB(64,64,67),RGB(58,58,61),RGB(90,90,96),0,RGB(255,255,255),RGB(255,107,101),0};
            }else{
                c={RGB(248,248,250),RGB(255,255,255),RGB(29,29,31),RGB(98,98,106),
                   RGB(229,229,234),RGB(233,233,237),RGB(255,255,255),0,RGB(255,255,255),RGB(202,42,40),0};
            }
            constexpr COLORREF accents[]={RGB(0,106,224),RGB(144,64,206),RGB(209,38,101),RGB(217,58,45),
                                          RGB(193,93,0),RGB(163,116,0),RGB(22,139,69),RGB(105,106,113)};
            c.accent=accents[std::clamp(accentIndex,0,7)];
            if(dark){
                c.accent=blend(c.accent,c.ink,.44f);
                c.onAccent=c.canvas;
            }
            c.hover=blend(c.card,c.accent,dark?.23f:.1f);
        }
        releaseFonts();
        auto font=[&](int height,int weight){
            return CreateFontW(-dip(height),0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
        };
        body=font(13,FW_NORMAL);bold=font(14,FW_SEMIBOLD);captionFont=font(12,FW_NORMAL);
        field=CreateSolidBrush(c.card);
        SendMessageW(child(Name),WM_SETFONT,WPARAM(body),FALSE);
        samples={};
        material=app.glass.glassPercent();
    }
    void create(){
        gp::GdiplusStartupInput options;
        if(gp::GdiplusStartup(&token,&options,nullptr)!=gp::Ok)throw std::runtime_error("library drawing");
        const auto instance=GetModuleHandleW(nullptr);
        auto button=[&](int id,const std::wstring& label){
            const auto role=isToggle(id)?BS_CHECKBOX:BS_PUSHBUTTON;
            auto w=CreateWindowExW(0,L"BUTTON",label.c_str(),WS_CHILD|WS_TABSTOP|role,
                0,0,1,1,window,HMENU(INT_PTR(id)),instance,nullptr);
            if(!w||!SetWindowSubclass(w,subclass,1,DWORD_PTR(this)))throw std::runtime_error("library control");
        };
        for(int i=0;i<itemCount;++i){
            if(i==weatherRow){
                button(PagePrev,L"上一个城市");button(PageNext,L"下一个城市");
                button(PageCity,L"选择城市");
            }
            button(ToggleGroup+i,std::wstring(L"显示")+catalog[i].name);
        }
        auto edit=CreateWindowExW(0,L"EDIT",nullptr,WS_CHILD|WS_TABSTOP|ES_AUTOHSCROLL,
            0,0,1,1,window,HMENU(Name),instance,nullptr);
        if(!edit||!SetWindowSubclass(edit,subclass,1,DWORD_PTR(this)))throw std::runtime_error("layout name");
        SendMessageW(edit,EM_SETLIMITTEXT,maxProfileName,0);
        SendMessageW(edit,EM_SETCUEBANNER,FALSE,LPARAM(L"输入布局名称"));
        button(Save,L"保存当前布局");
        for(int i=0;i<rows;++i){
            button(LayoutRow+2*i,L"应用");button(LayoutRow+2*i+1,L"删除");
        }
        button(Back,L"上一页");button(Forward,L"下一页");
    }
    void arrange(RECT next,int density,bool layouts){
        const bool reflow=!ready||dpi!=density||!EqualRect(&paneBounds,&next);
        const bool switched=profiles!=layouts;
        if(!reflow&&!switched&&theme==app.libraryTheme&&accentIndex==app.libraryAccent&&
           opaque==app.opaque&&contrast==app.contrast&&material==app.glass.glassPercent()){
            // Asynchronous weather searches don't necessarily change the saved layout.
            if(!profiles&&weatherTitle()!=paintedWeather){
                const auto area=box(149,5+weatherRow*rowHeight+45,162,23);
                InvalidateRect(window,&area,FALSE);
            }
            return;
        }
        if(switched){
            profiles=layouts;
            SetWindowTextW(window,profiles?L"我的布局":L"智能叠放");
            confirm=-1;
            flash({});
        }
        if(!reflow){sync();return;}
        paneBounds=next;
        dpi=std::max(1,density);
        SetWindowPos(window,nullptr,next.left,next.top,next.right-next.left,
                     next.bottom-next.top,SWP_NOACTIVATE|SWP_NOZORDER);
        style();
        auto move=[&](int id,int left,int top,int width,int height){
            const auto r=box(left,top,width,height);
            MoveWindow(child(id),r.left,r.top,r.right-r.left,r.bottom-r.top,FALSE);
        };
        for(int i=0;i<itemCount;++i)
            move(ToggleGroup+i,495,5+i*rowHeight+28,46,32);
        constexpr int weatherY=5+weatherRow*rowHeight+28;
        move(PagePrev,314,weatherY,32,32);move(PageNext,350,weatherY,32,32);
        move(PageCity,390,weatherY,94,32);
        move(Name,16,16,384,20);
        move(Save,431,8,129,36);
        for(int i=0;i<rows;++i){
            move(LayoutRow+2*i,392,72+i*profileHeight,68,30);
            move(LayoutRow+2*i+1,469,72+i*profileHeight,76,30);
        }
        move(Back,0,415,76,30);move(Forward,484,415,76,30);
        ready=true;
        sync();
    }

    void sync(){
        if(!ready||!window)return;
        if(theme!=app.libraryTheme||accentIndex!=app.libraryAccent||opaque!=app.opaque||
           contrast!=app.contrast)style();
        if(material!=app.glass.glassPercent()){samples={};material=app.glass.glassPercent();}
        offset=std::min(offset,std::max(0,count()-1)/rows*rows);
        if(confirm>=count())confirm=-1;
        for(auto w=GetWindow(window,GW_CHILD);w;w=GetWindow(w,GW_HWNDNEXT)){
            const int id=GetDlgCtrlID(w);
            bool show=profiles==(id<ToggleGroup);
            if(isToggle(id)){
                const int index=int(catalog[id-ToggleGroup].first);
                SendMessageW(w,BM_SETCHECK,app.shown(index)?BST_CHECKED:BST_UNCHECKED,0);
            }else if(id==PagePrev||id==PageNext||id==PageCity){
                if(id==PageCity){
                    const auto& city=app.state.cityAt(app.activeCard(weatherIndex));
                    SetWindowTextW(w,city.empty()?L"选择城市…":L"更换城市…");
                }
                EnableWindow(w,app.shown(weatherIndex));
            }
            if(isRow(id)){
                const int index=offset+(id-LayoutRow)/2;
                show=profiles&&index<count();
                if(show){
                    const bool remove=(id-LayoutRow)%2!=0;
                    const auto title=(remove?(index==confirm?L"确认删除 ":L"删除 "):L"应用 ")+app.state.profiles[index].name;
                    wchar_t before[64]{};
                    GetWindowTextW(w,before,64);
                    if(title!=before)SetWindowTextW(w,title.c_str());
                }
            }
            if(id==Back||id==Forward){
                show=profiles&&count()>rows;
                EnableWindow(w,id==Back?offset>0:offset+rows<count());
            }
            if(bool(GetWindowLongPtrW(w,GWL_STYLE)&WS_VISIBLE)!=show)ShowWindow(w,show?SW_SHOWNA:SW_HIDE);
        }
        RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
    }
    void flash(const std::wstring& message){
        if(!window)return;
        KillTimer(window,clearMessage);
        notice=message;
        if(!notice.empty())SetTimer(window,clearMessage,3600,nullptr);
        auto footer=box(0,455,panelWidth,35);
        InvalidateRect(window,&footer,FALSE);
    }

#include "LibraryArt.inl"

    void draw(HDC out){
        RECT r{};GetClientRect(window,&r);
        Buffer buf(out,r);auto dc=buf.dc;
        solid(dc,r,c.canvas);
        if(!profiles){
            drawCatalog(dc);
        }else{
            capsule(dc,box(0,8,416,36),dip(12),c.card,GetFocus()==child(Name)?c.accent:c.border);
            if(count()){
                const int n=std::min(rows,count()-offset);
                capsule(dc,box(0,58,panelWidth,profileHeight*n+2),dip(14),c.card,c.border);
                for(int i=0;i<n;++i){
                    const auto& saved=app.state.profiles[offset+i];
                    int top=59+profileHeight*i;
                    if(i)solid(dc,{dip(18),dip(top),dip(539),dip(top)+1},c.border);
                    text(dc,box(18,top+7,356,23),bold,c.ink,saved.name);
                    int visible=0;
                    for(auto& item:saved.slots)visible+=item.visible;
                    for(auto& item:saved.extras)visible+=item.slot.visible;
                    auto detail=std::to_wstring(visible)+L" 个小组件  ·  "+std::to_wstring(saved.zoom)+L"%";
                    if(saved.locked)detail+=L"  ·  已锁定位置";
                    text(dc,box(18,top+29,356,20),captionFont,c.secondary,detail);
                }
                if(count()>rows){
                    auto number=std::to_wstring(1+offset/rows)+L" / "+std::to_wstring((count()+rows-1)/rows);
                    text(dc,box(212,415,136,30),captionFont,c.secondary,number,DT_CENTER);
                }
            }else{
                auto tile=[&](int x,int y,int w,int h){
                    capsule(dc,box(x,y,w,h),dip(7),c.hover,c.accent);
                };
                tile(247,168,30,30);tile(283,168,30,30);tile(247,204,66,30);
                text(dc,box(0,252,panelWidth,23),bold,c.ink,L"还没有保存的布局",DT_CENTER);
                text(dc,box(0,281,panelWidth,22),captionFont,c.secondary,L"摆好小组件后，为当前桌面取一个名字。",DT_CENTER);
            }
        }
        const auto tip=profiles?L"切换布局会保留待办和特殊日期。":
            L"在桌面上滚动翻页后，自动切换会暂停 5 分钟。";
        text(dc,box(3,459,554,25),captionFont,notice.empty()?c.secondary:c.accent,
             notice.empty()?tip:notice);
    }
    void drawButton(HWND control,HDC out){
        RECT r{};GetClientRect(control,&r);
        Buffer buf(out,r);auto dc=buf.dc;
        const int id=GetDlgCtrlID(control);
        const bool active=IsWindowEnabled(control);
        const bool hot=active&&control==hovered;
        const bool down=active&&(SendMessageW(control,BM_GETSTATE,0,0)&BST_PUSHED);
        const bool focus=GetFocus()==control;
        const bool row=isRow(id);
        const bool primary=id==Save;
        auto base=row||id>=ToggleGroup?c.card:c.canvas;
        solid(dc,r,base);
        if(id>=ToggleGroup){
            drawCatalogControl(dc,r,id,active,hot,down,base);
        }else{
            std::wstring label;
            COLORREF ink=c.ink,fill=CLR_INVALID;
            if(primary){
                label=L"保存当前布局";
                ink=c.onAccent;fill=hot?blend(c.accent,c.ink,.09f):c.accent;
            }else if(row){
                const bool remove=(id-LayoutRow)%2!=0,ask=remove&&offset+(id-LayoutRow)/2==confirm;
                label=remove?(ask?L"确认删除":L"删除"):L"应用";
                ink=remove?c.red:c.accent;
                fill=hot||ask?blend(c.card,ink,.11f):CLR_INVALID;
            }else{
                label=id==Back?L"上一页":L"下一页";
                ink=active?c.accent:c.secondary;
                if(hot)fill=c.hover;
            }
            if(down&&!contrast)fill=blend(fill==CLR_INVALID?base:fill,c.ink,.13f);
            if(fill!=CLR_INVALID)capsule(dc,r,r.bottom/2,fill);
            text(dc,r,body,ink,label,DT_CENTER);
        }
        if(focus&&(SendMessageW(window,WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS)==0){
            InflateRect(&r,-1,-1);
            capsule(dc,r,r.bottom/2,CLR_INVALID,primary?c.onAccent:c.accent);
        }
    }
    void command(int id){
        if(!ready||app.modal)return;
        const int pending=std::exchange(confirm,-1);
        if(pending>=0)sync();
        flash({});
        if(!profiles){
            if(isToggle(id))app.toggleGroup(int(catalog[id-ToggleGroup].first));
            else if(app.shown(weatherIndex)){
                if(id==PagePrev||id==PageNext)app.cycleStack(weatherIndex,id==PagePrev?-1:1);
                else if(id==PageCity)
                    app.cards[app.activeCard(weatherIndex)].command(ChooseCity,-1,GetAncestor(window,GA_ROOT));
            }
            return;
        }
        if(id==Save){
            wchar_t input[maxProfileName+1]{};
            GetWindowTextW(child(Name),input,maxProfileName+1);
            std::wstring name(input);
            while(!name.empty()&&std::iswspace(name.back()))name.pop_back();
            while(!name.empty()&&std::iswspace(name.front()))name.erase(0,1);
            if(name.empty()){SetFocus(child(Name));flash(L"请先输入布局名称");return;}
            if(app.saveProfile(name)&&window){
                SetWindowTextW(child(Name),L"");
                for(int i=0;i<count();++i)if(app.state.profiles[i].name==name)offset=(i/rows)*rows;
                sync();
            }
        }else if(id==Back||id==Forward){
            offset=std::clamp(offset+(id==Back?-rows:rows),0,std::max(0,count()-1)/rows*rows);
            sync();
        }else if(isRow(id)){
            int index=offset+(id-LayoutRow)/2;
            if(index>=count())return;
            if(!((id-LayoutRow)%2))app.applyProfile(index);
            else if(pending==index){app.deleteProfile(index);sync();}
            else{confirm=index;flash(L"再点一次确认删除这套布局");sync();}
        }
    }
    bool key(HWND w,WPARAM value){
        if(value==VK_ESCAPE){
            if(auto it=std::find_if(app.cards.begin(),app.cards.end(),[](const Card& card){return card.held;});
                    it!=app.cards.end())it->closeGesture(false);
            else if(confirm>=0){confirm=-1;flash({});sync();}
            else app.endEditing();
            return true;
        }
        int id=GetDlgCtrlID(w);
        if(value==VK_TAB){
            auto parent=GetAncestor(window,GA_ROOT);
            SendMessageW(parent,WM_CHANGEUISTATE,MAKEWPARAM(UIS_CLEAR,UISF_HIDEFOCUS),0);
            auto next=GetNextDlgTabItem(parent,w==window?nullptr:w,GetKeyState(VK_SHIFT)<0);
            if(next)SetFocus(next);
            return true;
        }
        if(value==VK_RETURN){
            if(w!=window)command(id==Name?Save:id);
            return true;
        }
        if((value==VK_LEFT||value==VK_RIGHT)&&(id==PagePrev||id==PageNext)){
            const int next=value==VK_LEFT?PagePrev:PageNext;
            SetFocus(child(next));command(next);return true;
        }
        return false;
    }
    static LRESULT CALLBACK subclass(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR ref){
        auto& self=*reinterpret_cast<Panel*>(ref);
        const int id=GetDlgCtrlID(w);
        try{
            if(msg==WM_NCDESTROY){
                RemoveWindowSubclass(w,subclass,1);
                return DefSubclassProc(w,msg,wp,lp);
            }
            if(id==Name){
                if(msg==WM_IME_STARTCOMPOSITION)self.composing=true;
                if(msg==WM_IME_ENDCOMPOSITION||msg==WM_KILLFOCUS)self.composing=false;
                if(msg==WM_KEYDOWN&&wp=='A'&&GetKeyState(VK_CONTROL)<0){
                    SendMessageW(w,EM_SETSEL,0,-1);return 0;
                }
                if(self.composing&&(msg==WM_KEYDOWN||msg==WM_CHAR))return DefSubclassProc(w,msg,wp,lp);
            }
            if(msg==WM_KEYDOWN){
                if((lp&(1LL<<30))&&(wp==VK_RETURN||wp==VK_ESCAPE))return 0;
                if(self.key(w,wp))return 0;
            }
            if(msg==WM_CHAR&&(wp==VK_TAB||wp==VK_ESCAPE||wp==VK_RETURN))return 0;
            if(msg==WM_SETFOCUS||msg==WM_KILLFOCUS){
                InvalidateRect(id==Name?self.window:w,nullptr,FALSE);
            }
            if(id==Name){
                const auto result=DefSubclassProc(w,msg,wp,lp);
                // Win32 draws its native cue in the system gray even on a
                // dark application surface. Retain the EDIT's accessible cue,
                // but use the same contrast as other secondary labels.
                if((msg==WM_PAINT||msg==WM_PRINTCLIENT)&&GetFocus()!=w&&!GetWindowTextLengthW(w)){
                    HDC dc=msg==WM_PAINT?GetDC(w):HDC(wp);
                    if(dc){
                        RECT r{};GetClientRect(w,&r);
                        solid(dc,r,self.c.card);
                        SetBkMode(dc,TRANSPARENT);
                        text(dc,r,self.body,self.c.secondary,L"输入布局名称");
                        if(msg==WM_PAINT)ReleaseDC(w,dc);
                    }
                }
                return result;
            }
            if(msg==WM_PAINT){
                PAINTSTRUCT ps{};
                auto out=BeginPaint(w,&ps);
                try{self.drawButton(w,out);}catch(...){EndPaint(w,&ps);throw;}
                EndPaint(w,&ps);return 0;
            }
            if(msg==WM_PRINTCLIENT){self.drawButton(w,HDC(wp));return 0;}
            if(msg==WM_ERASEBKGND)return 1;
            if(msg==WM_MOUSELEAVE&&self.hovered==w){
                self.hovered=nullptr;
                InvalidateRect(w,nullptr,FALSE);
            }
            if(msg==WM_MOUSEMOVE&&self.hovered!=w){
                if(self.hovered)InvalidateRect(self.hovered,nullptr,FALSE);
                self.hovered=w;
                TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,w,0};
                TrackMouseEvent(&track);
                InvalidateRect(w,nullptr,FALSE);
            }
            if(msg==BM_SETSTATE||msg==WM_UPDATEUISTATE)InvalidateRect(w,nullptr,FALSE);
        }catch(...){
            self.flash(L"操作未完成，请重试");
            return 0;
        }
        return DefSubclassProc(w,msg,wp,lp);
    }
    LRESULT event(UINT msg,WPARAM wp,LPARAM lp){
        switch(msg){
        case WM_CREATE:create();return 0;
        case WM_CLOSE:app.endEditing();return 0;
        case WM_ACTIVATE:
            if(LOWORD(wp)==WA_INACTIVE){
                if(confirm>=0){confirm=-1;flash({});sync();}
            }
            break;
        case WM_KEYDOWN:if(key(window,wp))return 0;break;
        case WM_COMMAND:
            if(HIWORD(wp)==BN_CLICKED)command(LOWORD(wp));
            return 0;
        case WM_CTLCOLOREDIT:
            SetBkColor(HDC(wp),c.card);SetTextColor(HDC(wp),c.ink);
            return LRESULT(field);
        case WM_SETTINGCHANGE:case WM_THEMECHANGED:{
            if(ready){style();sync();}
            return 0;
        }
        case WM_TIMER:
            if(wp==clearMessage){
                confirm=-1;flash({});sync();
            }
            return 0;
        case WM_ERASEBKGND:return 1;
        case WM_PAINT:{
            PAINTSTRUCT ps{};
            HDC dc=BeginPaint(window,&ps);
            try{if(ready)draw(dc);}catch(...){EndPaint(window,&ps);throw;}
            EndPaint(window,&ps);return 0;
        }
        case WM_PRINTCLIENT:if(ready)draw(HDC(wp));return 0;
        case WM_DESTROY:
            ready=false;KillTimer(window,clearMessage);return 0;
        case WM_NCDESTROY:{
            auto w=window;
            SetWindowLongPtrW(w,GWLP_USERDATA,0);
            window=nullptr;
            return DefWindowProcW(w,msg,wp,lp);
        }
        }
        return DefWindowProcW(window,msg,wp,lp);
    }
    static LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
        auto self=reinterpret_cast<Panel*>(GetWindowLongPtrW(w,GWLP_USERDATA));
        if(msg==WM_NCCREATE){
            self=static_cast<Panel*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            self->window=w;
            SetWindowLongPtrW(w,GWLP_USERDATA,LONG_PTR(self));
        }
        if(!self)return DefWindowProcW(w,msg,wp,lp);
        try{return self->event(msg,wp,lp);}
        catch(...){
            if(msg==WM_CREATE)return -1;
            if(self->window)PostMessageW(w,WM_CLOSE,0,0);
            return 0;
        }
    }
};

Library::Library()=default;
Library::~Library(){close();}
void Library::open(App& host,HWND parent,RECT bounds,int effectiveDpi,bool profiles){
    if(!IsWindow(parent)||IsRectEmpty(&bounds))return;
    if(hwnd&&GetParent(hwnd)!=parent)close();
    if(!hwnd){
        WNDCLASSW cls{};
        cls.lpfnWndProc=Panel::proc;
        cls.hInstance=GetModuleHandleW(nullptr);
        cls.lpszClassName=panelClass;
        cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        if(!RegisterClassW(&cls)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return;
        panel=std::make_unique<Panel>(*this,host);
        if(!CreateWindowExW(WS_EX_CONTROLPARENT,panelClass,L"智能叠放",
            WS_CHILD|WS_CLIPCHILDREN|WS_CLIPSIBLINGS,0,0,1,1,parent,
            HMENU(5000),cls.hInstance,panel.get()))return;
    }
    try{panel->arrange(bounds,effectiveDpi,profiles);}catch(...){close();return;}
    if(!(GetWindowLongPtrW(hwnd,GWL_STYLE)&WS_VISIBLE))ShowWindow(hwnd,SW_SHOWNA);
}
void Library::close(){
    // The caller can be one of the panel's own message handlers. Keep its
    // storage alive until the next open, but release all window resources.
    if(hwnd)DestroyWindow(hwnd);
    if(panel&&!hwnd){
        panel->samples={};
        panel->glass.reset();
        panel->graphicsDevice=nullptr;
        panel->releaseFonts();
        if(panel->token){gp::GdiplusShutdown(panel->token);panel->token=0;}
    }
}
void Library::refresh(){if(hwnd)panel->sync();}
void Library::message(const std::wstring& value){if(hwnd)panel->flash(value);}
} // namespace widgets

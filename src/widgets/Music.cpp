#include "App.h"
#include "../GlassVisibility.h"
#include <commdlg.h>
#include <algorithm>
#include <cmath>

namespace widgets {
namespace {
constexpr int slot=int(Kind::Music);

int atTime(const luma::Lines& lines,int64_t time){
    auto after=std::upper_bound(lines.begin(),lines.end(),time,
        [](int64_t t,const luma::Line& line){return t<line.startMs;});
    if(after==lines.begin()||time>=(after-1)->endMs)return -1;
    return int(after-lines.begin()-1);
}

std::wstring timeLabel(int64_t ms){
    int64_t seconds=std::max<int64_t>(ms,0)/1000;
    return std::to_wstring(seconds/60)+(seconds%60<10?L":0":L":")+std::to_wstring(seconds%60);
}

struct Modal {
    App& app;
    HWND owner;
    HWND previous=GetForegroundWindow();
    Modal(App& a,HWND w):app(a),owner(w){a.modal=true;SetForegroundWindow(w);}
    ~Modal(){
        app.modal=false;
        if(previous&&previous!=owner&&GetForegroundWindow()==owner&&IsWindow(previous))
            SetForegroundWindow(previous);
    }
};
struct Popup {
    HMENU menu=CreatePopupMenu();
    ~Popup(){if(menu)DestroyMenu(menu);}
    void add(UINT cmd,PCWSTR text,bool enabled=true,bool checked=false)const{
        AppendMenuW(menu,MF_STRING|(enabled?0:MF_GRAYED)|(checked?MF_CHECKED:0),cmd,text);
    }
    void separator()const{AppendMenuW(menu,MF_SEPARATOR,0,nullptr);}
};
}

std::wstring MusicController::summary(const App& app)const{
    if(!app.visibleKind(Kind::Music))return L"已隐藏";
    const auto& v=app.cards[slot].view.music;
    if(!v.track.connected)return L"等待播放";
    if(v.track.buffering)return L"缓冲中";
    if(!v.track.playing)return L"已暂停";
    return L"播放中";
}

void MusicController::setCoverMode(App& app,bool cover){
    if(!app.awake||app.modal||app.locked||app.state.musicCover==cover)return;
    app.state.musicCover=cover;
    for(auto& card:app.cards)if(card.view.kind==Kind::Music){
        card.view.detail.open=cover;
        card.view.hovered=None;
        card.dirty=true;
    }
    app.save();
}

void MusicController::stop(App& app){
    if(app.root())KillTimer(app.root(),musicTimer);
    if(!started)return;
    started=false;
    lookup.request({},false);
    monitor.stop();
    app.cards[slot].view.music={};
    correction={};sessionOffset=0;
    nextVisibility=0;covered=false;visibleMask=0;
}

void MusicController::sync(App& app){
    auto& card=app.cards[slot];
    if(!app.awake||app.locked||!app.visibleKind(Kind::Music)||app.preview||
        (app.test&&!synthetic&&!liveTest)){
        stop(app);
        card.view.music.status=L"在网易云播放歌曲后自动连接";
        return;
    }
    if(!loaded){
        corrections.open(app.folder);
        loaded=true;
    }
    if(!started){
        try{
            monitor.start(true,synthetic,[root=app.root()]{PostMessageW(root,musicChanged,0,0);});
            started=true;
        }catch(...){
            card.view.music.status=L"媒体服务不可用，点此重试";
            card.dirty=true;
            return;
        }
    }
    nextVisibility=0;
    poll(app);
}

void MusicController::request(App& app){
    auto& v=app.cards[slot].view.music;
    v.lyrics.reset();v.current=-1;
    v.online=app.state.musicOnline;
    // Never submit metadata for the synthetic integration-test publisher.
    lookup.request(v.track,v.online&&!synthetic,correction.file,app.folder/L"lyrics");
}

void MusicController::poll(App& app){
    KillTimer(app.root(),musicTimer);
    auto& card=app.cards[slot];
    if(!started||app.locked)return;
    if(!std::any_of(app.cards.begin(),app.cards.end(),[&](const Card& c){
        return c.view.kind==Kind::Music&&app.state.slot(c.index).visible&&c.monitor!=app.fullscreen;
    })){monitor.showMeter(false);return;}
    const auto before=summary(app);
    auto& v=card.view.music;
    auto t=monitor.snapshot();
    auto& old=v.track;
    const bool switched=!old.sameSong(t)||t.connected!=old.connected;
    bool dirty=switched||t.levels!=old.levels||t.cover!=old.cover||t.playing!=old.playing||t.buffering!=old.buffering||
        t.estimated!=old.estimated||t.durationMs!=old.durationMs||t.canPrev!=old.canPrev||
        t.canNext!=old.canNext||t.canToggle!=old.canToggle;
    if(switched){
        correction=corrections.get(t);
        sessionOffset=0;
    }else if(old.estimated!=t.estimated)sessionOffset=0;
    const bool moved=t.positionMs!=old.positionMs;
    const bool second=t.positionMs/1000!=old.positionMs/1000;
    old=std::move(t);
    if(switched||v.online!=app.state.musicOnline)request(app);

    // Read the loading flag first so a lookup finishing between reads always
    // schedules at least one last poll, also when the player is paused.
    const bool loading=lookup.pending();
    auto lines=lookup.snapshot();
    const auto length=!old.connected?0:old.durationMs>0?old.durationMs:lookup.durationMs();
    dirty|=v.durationMs!=length;
    v.durationMs=length;
    std::wstring status;
    if(!old.connected){
        status=monitor.status();
        if(status.starts_with(L"在网易云")||status.empty())status=L"在网易云播放歌曲后自动连接";
        else if(status.starts_with(L"播放器已关闭"))status=L"打开网易云音乐并播放歌曲";
    }else if(!lines){
        if(loading)status=L"正在匹配歌词…";
        else if(!correction.file.empty())status=L"本地歌词不可用，点此重新选择";
        else if(!v.online)status=L"点此开启在线歌词或选择本地文件";
        else status=lookup.status()+L" · 歌词选项";
    }
    const auto ms=old.positionMs+(old.estimated?sessionOffset:correction.offset);
    const int index=lines?atTime(*lines,ms):-1;
    const bool timed=index>=0&&!(*lines)[index].words.empty();
    const bool longLine=index>=0&&(*lines)[index].text.size()>30;
    dirty|=status!=v.status||v.lyrics!=lines||v.current!=index||second||
           (moved&&(timed||longLine||!old.playing||app.test));
    v.current=index;v.lyrics=std::move(lines);v.timeMs=ms;v.status=std::move(status);
    if(summary(app)!=before)app.notifyPreferences();

    // Do not spend animation frames under an opaque window. Keep the media
    // clock running so the first visible frame is already in sync.
    const auto now=GetTickCount64();
    if(now>=nextVisibility||card.held){
        nextVisibility=now+700;
        std::array<HWND,maxCards> windows{};
        unsigned mask=0;
        for(const auto& c:app.cards)if(c.id==slot&&app.state.slot(c.index).visible&&c.monitor!=app.fullscreen){
            if(app.test||app.raised||c.held)mask|=1u<<c.index;
            else if(!IsIconic(c.hwnd))windows[c.index]=c.hwnd;
        }
        if(!app.test&&!app.raised)mask|=dock::visibleGlass(windows);
        if(mask&~visibleMask)dirty=true;
        visibleMask=mask;
        covered=!mask;
    }
    const bool meter=!covered && old.connected && old.netease;
    monitor.showMeter(meter);
    if(!covered&&dirty)for(auto& c:app.cards)if(visibleMask&(1u<<c.index))c.dirty=true;
    if(covered)SetTimer(app.root(),musicTimer,740,nullptr);
    else if(old.playing&&!old.buffering){
        UINT wait=(meter||timed)&&!app.reduced?50:app.test||longLine?100:meter?220:350;
        if(v.lyrics){
            // Wake at cue boundaries even for ordinary LRC with long silent gaps.
            const auto& all=*v.lyrics;
            auto next=std::upper_bound(all.begin(),all.end(),ms,
                [](int64_t time,const luma::Line& l){return time<l.startMs;});
            auto align=[&](int64_t end){
                if(end>ms&&end-ms<wait)wait=UINT(std::max<int64_t>(16,end-ms));
            };
            if(next!=all.end())align(next->startMs);
            if(index>=0)align(all[index].endMs);
        }
        if(loading)wait=std::min(wait,120u);
        SetTimer(app.root(),musicTimer,wait,nullptr);
    }else if(loading)SetTimer(app.root(),musicTimer,150,nullptr);
}

void MusicController::changeOnline(App& app,HWND owner){
    if(!app.state.musicOnline){
        if(MessageBoxW(owner,L"优先读取本地歌词。没有本地歌词时，会将歌名和歌手发送至 music.163.com，查询同步歌词。\n\n只为网易云音乐匹配，不上传音频。是否开启？",
                      L"在线匹配歌词",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES)return;
    }
    app.state.musicOnline=!app.state.musicOnline;
    app.save();
    if(started)poll(app);
}

void MusicController::action(App& app,int action,HWND owner){
    if(app.modal||app.locked)return;
    auto& card=app.cards[slot];
    if(!owner)owner=card.hwnd;
    if(action==MusicPlay||action==MusicPrev||action==MusicNext){
        if(!started)return;
        const auto& t=card.view.music.track;
        if(!t.sameSong(monitor.snapshot()))return;
        if(action==MusicPlay&&t.canToggle)monitor.command(luma::Command::Toggle);
        if(action==MusicPrev&&t.canPrev)monitor.command(luma::Command::Previous);
        if(action==MusicNext&&t.canNext)monitor.command(luma::Command::Next);
        return;
    }
    Modal dialog(app,owner);
    if(action==MusicOnline)changeOnline(app,owner);
    else if(action==MusicLyrics||action==MusicOptions)options(app,owner);
    card.over=false;card.view.hovered=None;card.dirty=true;
}

void MusicController::options(App& app,HWND owner){
    auto& card=app.cards[slot];
    const auto& v=card.view.music;
    const auto song=v.track;
    const auto lines=v.lyrics;
    const bool ready=song.connected&&started;
    enum : UINT { Online=1, Local, Forget, Retry, Earlier, Later, ResetOffset, Reconnect, Cue=100 };
    Popup popup;
    if(!popup.menu)return;
    if(!ready){
        popup.add(0,L"请在网易云音乐中开启系统媒体控件",false);
        popup.add(Reconnect,L"重新检测网易云音乐");
    }else{
        const auto label=lookup.status();
        if(!label.empty())popup.add(0,label.c_str(),false);
    }
    popup.add(Online,L"在线匹配歌词",true,app.state.musicOnline);
    popup.add(Local,L"选择本地歌词…",ready);
    if(ready&&!correction.file.empty())popup.add(Forget,L"取消本曲的文件关联");
    if(ready)popup.add(Retry,L"重新匹配");
    if(ready&&lines&&!lines->empty()){
        popup.separator();
        // Group cues by time range so even large files do not overflow a menu.
        auto menu=CreatePopupMenu();
        if(menu&&AppendMenuW(popup.menu,MF_POPUP,UINT_PTR(menu),L"选择正在唱的一句")){
            constexpr size_t group=16;
            const auto count=std::min<size_t>(lines->size(),1024);
            for(size_t start=0;start<count;start+=group){
                const auto end=std::min(start+group,count);
                auto page=menu;
                if(count>group){
                    page=CreatePopupMenu();
                    const auto range=timeLabel((*lines)[start].startMs)+L" – "+timeLabel((*lines)[end-1].startMs);
                    if(!page||!AppendMenuW(menu,MF_POPUP,UINT_PTR(page),range.c_str())){
                        if(page)DestroyMenu(page);
                        break;
                    }
                }
                for(size_t i=start;i<end;++i){
                    const auto& line=(*lines)[i];
                    auto row=timeLabel(line.startMs)+L"   "+line.text.substr(0,38);
                    if(!row.empty()&&IS_HIGH_SURROGATE(row.back()))row.pop_back();
                    for(auto& c:row)if(c<L' '||c==L'&')c=L' ';
                    AppendMenuW(page,MF_STRING|(v.current==int(i)?MF_CHECKED:0),Cue+i,row.c_str());
                }
            }
        }else if(menu)DestroyMenu(menu);
        popup.add(Earlier,L"歌词提前 0.1 秒");
        popup.add(Later,L"歌词延后 0.1 秒");
        const auto offset=song.estimated?sessionOffset:correction.offset;
        const auto reset=std::wstring(L"重置偏移   ")+(offset>0?L"+":L"")+std::to_wstring(offset)+L" ms";
        popup.add(ResetOffset,reset.c_str(),offset!=0);
    }
    RECT rect{};
    POINT anchor{};
    auto button=GetDlgItem(owner,MusicOptions);
    if(button&&GetWindowRect(button,&rect))anchor={rect.left,rect.bottom};
    else if(!GetCursorPos(&anchor)||!PtInRect(&card.layout.work,anchor))
        anchor={card.pos.x+card.layout.w/2,card.pos.y+card.layout.h/2};
    const auto cmd=TrackPopupMenuEx(popup.menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_WORKAREA,
                                     anchor.x,anchor.y,owner,nullptr);
    if(!cmd||app.locked)return;
    if(cmd==Online){changeOnline(app,owner);return;}
    if(cmd==Reconnect){
        if(started)monitor.setNeteaseOnly(true);
        sync(app);
        return;
    }
    if(!ready||!started)return;
    fs::path file;
    if(cmd==Local){
        std::wstring name(32768,L'\0');
        OPENFILENAMEW picker{};picker.lStructSize=sizeof(picker);picker.hwndOwner=owner;
        picker.lpstrTitle=L"为当前歌曲选择同步歌词";
        picker.lpstrFilter=L"同步歌词 (*.lrc, *.yrc)\0*.lrc;*.yrc\0";
        picker.lpstrFile=name.data();picker.nMaxFile=DWORD(name.size());
        picker.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_EXPLORER|OFN_DONTADDTORECENT;
        if(!GetOpenFileNameW(&picker))return;
        file=name.c_str();
    }
    // The player can switch songs during either modal dialog.
    if(!started||app.locked)return;
    auto now=monitor.snapshot();
    if(!song.sameSong(now)||!v.track.sameSong(song)){
        app.warn(L"已切换歌曲，请为当前曲目重新选择。");return;
    }
    bool save=false;
    if(cmd==Local||cmd==Forget){
        correction.file=file;save=true;
    }else if(cmd==Earlier||cmd==Later||cmd==ResetOffset||cmd>=Cue){
        auto offset=now.estimated?sessionOffset:int64_t(correction.offset);
        if(cmd==Earlier)offset+=100;
        if(cmd==Later)offset-=100;
        if(cmd==ResetOffset)offset=0;
        if(cmd>=Cue){
            if(!lines||size_t(cmd-Cue)>=lines->size()||lines!=v.lyrics)return;
            offset=(*lines)[cmd-Cue].startMs-now.positionMs;
        }
        if(!now.estimated&&std::abs(offset)<=120000){
            correction.offset=int(offset);save=true;
        }else if(now.estimated)sessionOffset=offset;
        else {app.warn(L"当前偏移超过两分钟，请检查歌曲版本或更换歌词。");return;}
    }
    if(save&&!corrections.set(now,correction))app.warn(L"无法保存本曲的歌词设置。");
    if(cmd==Local||cmd==Forget||cmd==Retry)request(app);
    poll(app);
    card.dirty=true;
}
} // namespace widgets

// Offline by default. --capture only saves our synthetic track's music HWND.
// --live observes an existing NetEase session with online matching enabled.
// It never captures content or sends any command to the real player.
// --live-meter records only the bar region, with online lookup disabled.
#include "DockShell.h"
#include "widgets/Storage.h"
#include "widgets/Layout.h"
#include "../tools/FakePlayer.h"
#include "TaskRecording.h"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
namespace fs=std::filesystem;
std::ofstream logFile;
void note(const std::string& text){
    if(logFile)logFile<<text<<std::endl;
    std::cout<<text<<std::endl;
}
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
template<class F> void until(F condition,const char* reason,DWORD timeout=6500){
    const auto deadline=GetTickCount64()+timeout;
    do{
        if(condition())return;
        Sleep(40);
    }while(GetTickCount64()<deadline);
    throw std::runtime_error(reason);
}

class Child {
    HANDLE process{};
    DWORD pid{};
    bool player=false;
public:
    Child(const fs::path& exe,const fs::path& data,bool isPlayer,bool live=false,bool meterOnly=false):player(isPlayer){
        auto cmd=L"\""+exe.wstring()+L"\"";
        if(!player)cmd+=L" --data-dir=\""+data.wstring()+L"\" --test --defer-weather "+
            (meterOnly?L"--music-live":live?L"--music-live --enable-online-lyrics":L"--music-test");
        PROCESS_INFORMATION pi{};
        STARTUPINFOW si{};si.cb=sizeof(si);
        check(CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,
                             nullptr,data.c_str(),&si,&pi)!=FALSE,"cannot start test child");
        CloseHandle(pi.hThread);
        process=pi.hProcess;pid=pi.dwProcessId;
    }
    Child(const Child&)=delete;
    Child& operator=(const Child&)=delete;
    bool owns(HWND w)const{
        DWORD owner{};
        return process&&WaitForSingleObject(process,0)==WAIT_TIMEOUT&&w&&
               GetWindowThreadProcessId(w,&owner)&&owner==pid;
    }
    HWND find(PCWSTR cls,PCWSTR title=nullptr)const{
        HWND w{};
        while((w=FindWindowExW(nullptr,w,cls,title))!=nullptr)if(owns(w))return w;
        return nullptr;
    }
    HWND root()const{
        return player?find(L"STATIC",fixture::window):find(L"LumaDock.Window");
    }
    HWND card()const{return find(L"LumaWidgets.Card",L"LumaWidgets.Music");}
    void tell(UINT cmd,WPARAM position)const{
        HWND w=root();
        check(player&&owns(w)&&PostMessageW(w,cmd,position,0),"test publisher unavailable");
    }
    void close(){
        HWND w=root();
        check(owns(w)&&PostMessageW(w,WM_CLOSE,0,0),"cannot close test child");
        DWORD status=1;
        check(WaitForSingleObject(process,7000)==WAIT_OBJECT_0&&GetExitCodeProcess(process,&status)&&!status,
              "test child did not exit cleanly");
        CloseHandle(process);
        process=nullptr;
    }
    ~Child(){
        if(!process)return;
        if(HWND w=root()){PostMessageW(w,WM_CLOSE,0,0);WaitForSingleObject(process,5000);}
        CloseHandle(process);
    }
};

// Only create a capture item for the verified synthetic session's music
// card. Preserve the compositor's original alpha outside the glass surface.
void capture(const Child& owner,HWND w,const fs::path& path,bool night){
    check(owner.owns(w)&&owner.card()==w&&IsWindowVisible(w)&&GetPropW(w,L"MusicConnected"),
          "capture target changed");
    auto [sw,sh,pixels]=window_probe::capture(owner,w,path);
    check(owner.card()==w&&pixels[3]<12&&pixels.back()<12,"lost isolated card");
    note("PASS captured only music HWND: "+path.filename().string());
    // A non-empty thumbnail alone is insufficient. Check that the actual
    // decoded artwork changed from a sunset to a blue sky in the two frames.
    int warmth=0,samples=0;
    constexpr int h=widgets::side+widgets::margin*2;
    for(int y=23;y<38;++y)for(int x=31;x<60;++x){
        const auto px=int(sw)/2+MulDiv(x-widgets::wide/2,sh,h);
        const auto py=int(sh)/2+MulDiv(y-widgets::side/2,sh,h);
        check(UINT(px)<sw&&UINT(py)<sh,"unexpected cover position");
        auto p=pixels.data()+4*(sw*py+px);
        warmth+=int(p[2])-int(p[0]);
        ++samples;
    }
    note("cover red - blue = "+std::to_string(warmth/samples));
    check((night?-warmth:warmth)>samples*15,"rendered artwork mismatch");
}

LPARAM pointOnCard(const Child& owner,HWND card,int x,int y){
    RECT r{};
    check(owner.owns(card)&&owner.card()==card&&GetClientRect(card,&r)&&IsWindowVisible(card),
          "missing music card");
    constexpr int h=widgets::side+2*widgets::margin;
    const int px=r.right/2+MulDiv(x-widgets::wide/2,r.bottom,h);
    const int py=r.bottom/2+MulDiv(y-widgets::side/2,r.bottom,h);
    return MAKELPARAM(px,py);
}

void click(const Child& owner,HWND card,int x){
    const auto point=pointOnCard(owner,card,x,140);
    for(auto msg:{WM_MOUSEMOVE,WM_LBUTTONDOWN,WM_LBUTTONUP}){
        DWORD_PTR result{};
        check(owner.owns(card)&&SendMessageTimeoutW(card,msg,msg==WM_LBUTTONDOWN?MK_LBUTTON:0,
              point,SMTO_ABORTIFHUNG|SMTO_ERRORONEXIT,2000,&result),"card input");
    }
    if(owner.owns(card))PostMessageW(card,WM_MOUSELEAVE,0,0);
}

void run(const fs::path& exe,const fs::path& player,const fs::path& out,bool snapshots,bool live,bool meterOnly){
    check(fs::is_regular_file(exe)&&!_wcsicmp(exe.filename().c_str(),L"LumaTiles.exe")&&
          (live||fs::is_regular_file(player)),"expected LumaTiles.exe and adjacent fake_player.exe");
    check(fs::create_directories(out),"use a new test directory");
    logFile.open(out/L"probe.log");
    check(logFile.good(),"cannot write log");
    const auto data=out/L"data";
    check(fs::create_directories(data/L"lyrics"),"lyrics folder");
    auto fixtureFile=[&](PCWSTR title,PCWSTR ext,const char* content){
        auto file=std::wstring(fixture::artist)+L" - "+title+ext;
        std::ofstream lyrics(data/L"lyrics"/file,std::ios::binary);
        check(bool(lyrics<<content<<std::flush),"write test lyrics");
    };
    if(!live)fixtureFile(fixture::first,L".lrc",
        "[00:00.00]我把晚霞寄到你的窗前\n[00:15.00]沿着风来的方向\n[00:36.00]一朵云替我落款\n");
    if(!live)fixtureFile(fixture::second,L".yrc",
        "[0,9000](0,1900,0)海风(1900,2300,0)捎来(4200,2200,0)一船(6400,2600,0)星光\n"
        "[9000,8000](9000,3200,0)灯塔(12200,4800,0)轻轻摇晃\n");
    widgets::State state;
    for(auto& slot:state.slots)slot.visible=false;
    auto& music=state.slots.back();
    music.visible=music.placed=true;music.x=.64;music.y=.43;
    state.zoom=120;
    dock::Config cfg;cfg.hidden=true;
    // Keep the wallpaper identical across the isolated playing/hover pair,
    // including when the desktop is occluded by another application.
    if(snapshots||meterOnly)cfg.wallpaperMode=2;
    check(widgets::saveState(data,state)&&dock::save(data.wstring(),cfg),"cannot seed widget config");
    Child app(exe,data,false,live,meterOnly);
    HWND card{};
    until([&]{return (card=app.card())&&IsWindowVisible(card)&&GetPropW(card,L"GlassPreset");},
          "music widget not rendered",12000);
    auto prop=[&](PCWSTR key){
        check(app.owns(card),"music card disappeared");
        return int(INT_PTR(GetPropW(card,key)));
    };
    auto line=[&]{return prop(L"MusicLine");};
    auto playing=[&]{return prop(L"MusicPlaying");};
    auto position=[&]{return prop(L"MusicPosition")-1;};
    auto duration=[&]{return prop(L"MusicDuration");};
    auto meter=[&]{
        const auto value=prop(L"MusicMeter");
        check(value>=0&&value<=1000,"music meter outside normalized range");
        return value;
    };
    auto cover=[&]{return prop(L"MusicCover");};
    auto connected=[&]{return prop(L"MusicConnected");};
    auto buffering=[&]{return prop(L"MusicBuffering");};
    auto record=[&](const char* label){
        note(std::string(label)+" connected="+std::to_string(connected())+" play="+std::to_string(playing())+
             " buffering="+std::to_string(buffering())+" ms="+std::to_string(position())+
             " line="+std::to_string(line())+" cover="+std::to_string(cover()));
    };
    if(meterOnly){
        const auto deadline=GetTickCount64()+5000;
        while(GetTickCount64()<deadline&&(!connected()||!playing()||!meter()))Sleep(50);
        if(connected()){
            const bool varied=window_probe::recordMeter(app,card,out/L"meter.gif");
            note("Live meter: connected=1 meter_changed="+std::to_string(varied));
        }else note("Live meter: connected=0 meter_changed=0");
        app.close();
        return;
    }
    if(live){
        auto untilTime=GetTickCount64()+15000;
        while(GetTickCount64()<untilTime&&(!cover()||!prop(L"MusicLyricsReady")))Sleep(200);
        const auto start=position();
        bool active=false,hasDuration=false,meterChanged=false;
        // MusicMeter is the latest displayed column in thousandths, not raw
        // audio. Convert the two 14 DIP excursions of MusicArt to the test
        // card's scale. Only report aggregate variation, never song content.
        RECT bounds{};
        check(GetClientRect(card,&bounds)&&bounds.bottom>0,"music meter bounds");
        auto pixels=[&](int delta){
            return MulDiv(delta*28,bounds.bottom,1000*(widgets::side+2*widgets::margin));
        };
        std::vector<int> samples;
        int prior=-1,steps=0,quiet=0,paused=0,pausedNonzero=0;
        for(int i=0;i<120;++i){
            Sleep(50);
            active|=line()>0;
            hasDuration|=connected()&&duration()>0;
            const int level=meter();
            if(playing()&&!buffering()){
                meterChanged|=prior>=0&&prior!=level;
                if(prior>=0&&pixels(std::abs(level-prior))>=3)++steps;
                if(level==0)++quiet;
                samples.push_back(level);
                prior=level;
            }else{
                if(prior<0){
                    ++paused;
                    if(level)++pausedNonzero;
                }
                prior=-1;
            }
        }
        std::sort(samples.begin(),samples.end());
        const size_t trim=samples.size()/10;
        const int spread=samples.empty()?0:pixels(samples[samples.size()-1-trim]-samples[trim]);
        note("Live: connected="+std::to_string(connected())+" playing="+std::to_string(playing())+
             " buffering="+std::to_string(buffering())+" cover="+std::to_string(cover())+
             " lyrics="+std::to_string(prop(L"MusicLyricsReady"))+" timed="+std::to_string(prop(L"MusicTimed"))+
             " estimated="+std::to_string(prop(L"MusicEstimated"))+" line_active="+std::to_string(active)+
             " clock_advanced="+std::to_string(position()>start+1500)+
             " duration_valid="+std::to_string(hasDuration)+" meter_changed="+std::to_string(meterChanged)+
             " playing_samples="+std::to_string(samples.size())+" silent_samples="+std::to_string(quiet)+
             " meter_p90_p10_px="+std::to_string(spread)+" steps_ge_3px="+std::to_string(steps)+
             " paused_or_buffering_samples="+std::to_string(paused)+" paused_nonzero="+std::to_string(pausedNonzero));
        widgets::State saved;
        check(widgets::loadState(data,saved)&&saved.musicOnline,"online preference was not saved");
        // Paused playback and silent passages cannot prove that levels vary.
        // Report the observation without controlling the real player.
        if(connected())check(cover()&&prop(L"MusicLyricsReady"),"no ready session with artwork and lyrics");
        app.close();
        return;
    }
    try{
        check(!connected()&&!line()&&!cover(),"unexpected music source before test");
        Child source(player,data,true);
        until([&]{return source.root()&&connected()&&playing()&&cover()&&line()==1;},
              "no SMTC song, first LRC line or cover",12000);
        until([&]{return duration()==60000;},"missing 60 second track duration");
        record("PASS first track");
        if(snapshots){Sleep(370);capture(app,card,out/L"music.png",false);}
        click(app,card,263);
        until([&]{return connected()&&!playing()&&!buffering()&&line()==1;},"pause through card");
        Sleep(300);const auto paused=position();Sleep(540);
        check(!playing()&&std::abs(paused-position())<=75,"pause clock");
        check(meter()==0&&duration()==60000,"pause meter or duration");
        record("PASS pause from widget, meter at rest and duration retained");
        if(snapshots){
            // A local mouse-move message targets the isolated card without
            // moving the user's cursor, pressing a button or opening a menu.
            const auto point=pointOnCard(app,card,94,88);
            check(app.owns(card)&&PostMessageW(card,WM_MOUSEMOVE,0,point),"hover lyric");
            until([&]{return prop(L"MusicLyricHover")!=0;},"lyric hover not rendered");
            Sleep(300);
            capture(app,card,out/L"music-hover.png",false);
            check(prop(L"MusicLyricHover")&&!playing()&&meter()==0,"lost paused lyric hover");
            check(app.owns(card)&&PostMessageW(card,WM_MOUSELEAVE,0,0),"leave lyric");
            until([&]{return !prop(L"MusicLyricHover");},"lyric hover not cleared");
        }
        click(app,card,263);
        until([&]{return playing()&&position()>=paused+260;},"resume through card");
        record("PASS resume from widget");
        source.tell(fixture::freeze,14500);
        until([&]{return buffering()&&line()==1&&std::abs(position()-14500)<200;},"buffer detection");
        Sleep(720);
        check(buffering()&&line()==1&&std::abs(position()-14500)<200,"lyric advanced during stall");
        record("PASS frozen at repeated timestamp");
        source.tell(fixture::release,14500);
        until([&]{return playing()&&!buffering()&&line()==2&&position()>=15000;},"buffer recovery");
        record("PASS next LRC line after recovery");
        source.tell(fixture::seek,36700);
        until([&]{return line()==3&&position()>=36000;},"seek to third line");
        record("PASS seek");
        click(app,card,312);
        until([&]{return playing()&&cover()&&line()==1&&position()>=0&&position()<7000;},
              "next track from widget");
        record("PASS second track");
        until([&]{return position()>=3000&&position()<8800&&line()==1;},"advance YRC");
        if(snapshots)capture(app,card,out/L"music-yrc.png",true);
        // 9 s advances only the YRC fixture. The LRC would still be on line 1.
        source.tell(fixture::seek,10400);
        until([&]{return line()==2&&position()>=9000&&position()<15000;},"second YRC line");
        record("PASS YRC line");
        click(app,card,214);
        until([&]{return line()==1&&cover()&&position()<5000;},"previous track from widget");
        source.tell(fixture::seek,10600);
        until([&]{return line()==1&&position()>=10000&&position()<15000;},"back to LRC track");
        record("PASS previous from widget");
        source.close();
        until([&]{return !connected()&&!cover()&&!playing()&&!line()&&!meter()&&!duration();},"disconnected state");
        record("PASS closed player clears state");
    }catch(...){
        if(app.owns(card))record("last");
        throw;
    }
    app.close();
    note("PASS music widget end-to-end");
}
}
int wmain(int argc,wchar_t** argv){
    try{
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        const bool meterOnly=argc==4&&!wcscmp(argv[3],L"--live-meter");
        const bool live=meterOnly||(argc==4&&!wcscmp(argv[3],L"--live"));
        check(argc==3||live||(argc==4&&!wcscmp(argv[3],L"--capture")),
              "usage: music_probe.exe dist\\LumaTiles.exe qa\\new-folder [--capture | --live | --live-meter]");
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
        run(fs::absolute(argv[1]),fs::absolute(argv[0]).parent_path()/L"fake_player.exe",
            fs::absolute(argv[2]),argc==4&&!live,live,meterOnly);
        return 0;
    }catch(const winrt::hresult_error& error){
        note("FAIL HRESULT "+std::to_string(error.code().value)+" "+winrt::to_string(error.message()));
    }catch(const std::exception& error){note(std::string("FAIL ")+error.what());}
    return 1;
}

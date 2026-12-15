#ifdef NDEBUG
#undef NDEBUG
#endif
#include "Lyrics.h"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>
#include <winrt/base.h>

using namespace luma;
using namespace std::chrono_literals;
namespace fs=std::filesystem;

void waitForResult(Lyrics& lyrics) {
    for (int i=0;i<300 && lyrics.status()==L"正在匹配歌词";++i) std::this_thread::sleep_for(10ms);
    assert(lyrics.status()!=L"正在匹配歌词");
}

int main(int argc,char** argv) {
    // Explicit network smoke test with a fixed public title. Never run by ctest.
    if (argc==2 && std::string_view(argv[1])=="--public-track") {
        Lyrics lyrics;
        Track t;
        t.netease=true;
        t.title=L"起风了";
        t.artist=L"冯沁苑(买辣椒也用券)";
        // Like the Windows client without a timeline, rely on catalog length.
        t.durationMs=0;
        lyrics.request(t,true);
        for (int i=0;i<150 && lyrics.status()==L"正在匹配歌词";++i) std::this_thread::sleep_for(100ms);
        auto lines=lyrics.snapshot();
        auto duration=lyrics.durationMs();
        std::cout<<"LRC lines: "<<(lines?lines->size():0)<<", duration (ms): "<<duration<<std::endl;
        t.title=L"我记得";
        t.artist=L"赵雷";
        t.durationMs=329891;
        lyrics.request(t,true);
        for (int i=0;i<150 && lyrics.status()==L"正在匹配歌词";++i) std::this_thread::sleep_for(100ms);
        auto yrc=lyrics.snapshot();
        auto karaoke=yrc?std::count_if(yrc->begin(),yrc->end(),[](auto& l){return !l.words.empty();}):0;
        std::cout<<"YRC lines: "<<(yrc?yrc->size():0)<<", with timing: "<<karaoke<<std::endl;
        return lines && !lines->empty() && duration>0 && karaoke>0 ? 0 : 1;
    }
    using lyric_detail::matchesArtist;
    using lyric_detail::sameTitle;
    assert(matchesArtist(L"买辣椒也用券",L"冯沁苑（买辣椒也用券）"));
    assert(matchesArtist(L"冯沁苑 (买辣椒也用券) / 其他",L"冯沁苑"));
    assert(matchesArtist(L"星尘 feat.   Pearl  Moon",L"PEARL MOON"));
    assert(matchesArtist(L"天边，蓝色　海洋",L"蓝色海洋"));
    assert(!matchesArtist(L"梁同学",L"梁同学的乐队"));
    assert(!matchesArtist(L"歌手A",L"歌手B (原唱 歌手A)"));
    assert(!matchesArtist(L"歌手A (乐队)",L"歌手B (乐队)"));
    assert(!matchesArtist(L"歌手A",L"歌手B"));
    assert(sameTitle(L"夜色（Live）",L"夜 色 (live)"));
    assert(!sameTitle(L"夜色",L"夜色 (Live)"));
    assert(!sameTitle(L"夜色",L"夜色 Remix"));
    winrt::init_apartment();
    Track m;
    m.title=L"夜色"; m.artist=L"小满"; m.durationMs=132000;
    constexpr std::wstring_view search=LR"json({"result":{"songs":[
        {"name":"夜色 (Remix)","artists":[{"name":"小满"}],"duration":132000,"id":1},
        {"name":"夜色","artists":[{"name":"其他"}],"duration":132000,"id":2},
        {"name":"夜色","artists":[{"name":"小满"}],"duration":144000,"id":3},
        {"name":"夜色","artists":[{"name":"Summer","alias":["小满"]}],"duration":132004,"id":4}
    ]}})json";
    int64_t duration=0;
    assert(lyric_detail::matchSearch(m,search,&duration)==4 && duration==132004);
    m.durationMs=0;
    assert(lyric_detail::matchSearch(m,search,&duration)==3 && duration==144000);
    for (auto ms : {L"0",L"-1",L"1000.5",L"86400001",L"1e32",L"null",L"\"123\""}) {
        auto json=std::wstring(LR"({"result":{"songs":[{"name":"夜色","artists":[{"name":"小满"}],"id":3,"duration":)")+
                  ms+LR"(}]}})";
        duration=42;
        assert(lyric_detail::matchSearch(m,json,&duration)==3 && duration==0);
    }
    m.artist=L"无关歌手";
    duration=42;
    assert(lyric_detail::matchSearch(m,search,&duration)==0 && duration==0);
    assert(lyric_detail::matchSearch(m,LR"({"result":{"songCount":0}})")==0);
    winrt::uninit_apartment();
    auto noTitle=parseLyrics(L"[ti:月色]\n[00:00]月色\n[00:00.0]第一句\n[ 00:12.03 ]月色\n[Offset:-15]");
    assert(noTitle.size()==2 && noTitle[0].text==L"第一句" && noTitle[1].startMs==12045);
    assert(parseLyrics(L"[ti:月色]\n[00:00]月色").empty());
    assert(parseLyrics(L"[0,300](0,300,0)月色",L"月色").size()==1);
    auto basic=parseLyrics(L"\ufeff[ar:作者]\r\n[00:09.7][00:05.050] 两个时间 \n"
                            L"[00:03:12]第一句🙂\n[00:03.12]翻译\n[00:13]\n[offset:+120]");
    assert(basic.size()==3 && basic[0].text==L"第一句🙂" && basic[0].startMs==3000);
    assert(basic[0].endMs==4930 && basic[1].text==L"两个时间" && basic[1].words.empty());
    assert(basic[2].text==basic[1].text && basic[2].startMs==9580);
    assert(basic[2].endMs==12880);
    auto e=parseLyrics(L"[offset:-30]\n[00:01.00]<00:01.00>Blue <00:01.42>sky<00:01.90>");
    assert(e.size()==1 && e[0].text==L"Blue sky" && e[0].words.size()==2);
    assert(e[0].words[0].text==L"Blue " && e[0].words[0].startMs==1030);
    assert(e[0].words[0].endMs==1450 && e[0].words[1].endMs==1930 && e[0].endMs==1930);
    auto y=parseLyrics(L"{\"t\":210}\n[1500,1300](1500,50,0)云(1550,1250,0)间 (夜)\n");
    assert(y.size()==1 && y[0].startMs==1500 && y[0].endMs==2800);
    assert(y[0].text==L"云间 (夜)" && y[0].words.size()==2 && y[0].words[1].endMs==2800);
    assert(parseLyrics(L"invalid\n[00:66.7]X\n[000000000000:01]Y\n[00:01.1]\n[ti:曲名]").empty());
    assert(parseLyrics(L"[00:08.00]<00:10.00>x<00:08.00>y").at(0).words.empty());
    assert(parseLyrics(std::wstring(1024*1024+1,L'0')).empty());
    auto withLength=parseLyrics(L"[00:01]第一句\n[Length: 03:07.25 ]\n[offset:+100]",{},&duration);
    assert(withLength.size()==1 && withLength[0].startMs==900 && duration==187250);
    for (auto value : {L"00:00",L"-1:20",L"01:60",L"01:20:00",L"00:01",L"1440:00",L"09:1"}) {
        duration=42;
        auto lrc=std::wstring(L"[length:")+value+L"]\n[00:02]第一句";
        assert(parseLyrics(lrc,{},&duration).size()==1 && duration==0);
    }

    auto dir=fs::temp_directory_path() / ("luma-lyrics-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directory(dir);
    auto a=dir/L"春天.lrc",b=dir/L"夏天.yrc",bad=dir/L"invalid.lrc";
    std::ofstream(a,std::ios::binary)<<"\xef\xbb\xbf[length:02:07]\n[00:01.00]春天";
    {
        std::wstring s=L"\ufeff[2300,200](2300,200,0)夏天";
        std::ofstream(b,std::ios::binary).write(reinterpret_cast<const char*>(s.data()),
                                               static_cast<std::streamsize>(s.size()*sizeof(wchar_t)));
    }
    std::ofstream(bad,std::ios::binary)<<"[00:00]\xff";
    Lyrics lyrics;
    Track missing;
    missing.title=L"测试曲名只用于离线检查";
    missing.netease=true;
    lyrics.request(missing,false);
    waitForResult(lyrics);
    assert(lyrics.status()==L"未找到本地歌词 · 在线已关");
    // A matching local file wins even with online lookup enabled. An absent
    // artist would have prevented a remote match, so this never uses HTTP.
    Track local=missing;
    local.title=L"夏天";
    lyrics.request(local,true,{},dir);
    waitForResult(lyrics);
    assert(lyrics.status()==L"本地歌词 · 逐字" && lyrics.snapshot()->at(0).text==L"夏天");
    assert(lyrics.durationMs()==0);
    local.title=L"春天";
    lyrics.request(local,true,{},dir);
    waitForResult(lyrics);
    assert(lyrics.durationMs()==127000 && lyrics.status()==L"本地歌词 · 逐行");
    lyrics.request(missing,true);
    assert(lyrics.durationMs()==0);
    waitForResult(lyrics);
    assert(lyrics.status()==L"歌手信息缺失");
    lyrics.request({},false,a);
    waitForResult(lyrics);
    assert(lyrics.snapshot() && lyrics.snapshot()->at(0).text==L"春天");
    assert(lyrics.durationMs()==127000);
    for (int i=0;i<50;i++) lyrics.request({},false,a);
    lyrics.request({},false,b);
    waitForResult(lyrics);
    assert(lyrics.snapshot() && lyrics.snapshot()->at(0).text==L"夏天");
    assert(lyrics.durationMs()==0);
    lyrics.request({},false,bad);
    waitForResult(lyrics);
    assert(!lyrics.snapshot());
    lyrics.request({},false,a);
    lyrics.request({},false);
    std::this_thread::sleep_for(20ms);
    assert(!lyrics.snapshot() && lyrics.status().empty() && lyrics.durationMs()==0);
    fs::remove(a);
    fs::remove(b);
    fs::remove(bad);
    fs::remove(dir);
}

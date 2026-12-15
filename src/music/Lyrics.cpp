#include "Lyrics.h"
#include <windows.h>
#include <winhttp.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <fstream>
#include <mutex>
#include <optional>
#include <thread>

namespace luma {
namespace {
namespace fs = std::filesystem;
using namespace winrt::Windows::Data::Json;
using View = std::wstring_view;
using Time = int64_t;
constexpr size_t maxBytes = 1024*1024;
constexpr Time maxTime = 86'400'000;

View trim(View s) {
    constexpr View ws=L" \t\r\n\ufeff\u00a0\u3000";
    auto a = s.find_first_not_of(ws);
    return a == View::npos ? View{} : s.substr(a, s.find_last_not_of(ws) - a + 1);
}
int number(View s) {
    if (s.empty() || s.size() > 8) return -1;
    int result=0;
    for (auto c : s) {
        if (c<L'0' || c>L'9') return -1;
        result=result*10 + c-L'0';
    }
    return result;
}

Time stamp(View s) {
    auto colon=s.find(L':');
    if (colon == View::npos) return -1;
    int min=number(s.substr(0, colon));
    s.remove_prefix(colon+1);
    auto dot=s.find_first_of(L".:,");
    int sec=number(s.substr(0,dot)), ms=0;
    if (dot!=View::npos) {
        auto frac=s.substr(dot+1);
        ms=number(frac);
        if (ms<0 || frac.size()>3) return -1;
        if (frac.size()==1) ms*=100;
        if (frac.size()==2) ms*=10;
    }
    if (min<0 || min>=1440 || sec<0 || sec>=60) return -1;
    return min*60000 + sec*1000 + ms;
}
bool interval(View s, Time& start, Time& len) {
    auto comma=s.find(L',');
    if (comma==View::npos) return false;
    start=number(s.substr(0,comma));
    s.remove_prefix(comma+1);
    len=number(s.substr(0,s.find(L',')));
    return start>=0 && len>=0 && start+len<=maxTime;
}
// Keep spaces within timed words so concatenation exactly matches displayed text.
void parseWords(Line& line, View s, bool yrc) {
    const auto open=yrc? L'(' : L'<', close=yrc? L')' : L'>';
    Time start=line.startMs, len=0;
    size_t segment=0;
    auto append=[&](View part) {
        if (part.empty()) return;
        line.text+=part;
        line.words.push_back({start,len?start+len:0,std::wstring(part)});
    };
    bool timed=false;
    for (size_t i=0; i<s.size(); ++i) {
        if (s[i]!=open) continue;
        auto end=s.find(close,i+1);
        if (end==View::npos) break;
        auto tag=s.substr(i+1,end-i-1);
        Time next=0, dur=0;
        if (yrc?!interval(tag,next,dur):(next=stamp(tag))<0) continue;
        append(s.substr(segment,i-segment));
        if (!line.words.empty() && !line.words.back().endMs) line.words.back().endMs=next;
        start=next; len=dur;
        timed=true;
        segment=end+1;
        i=end;
    }
    append(s.substr(segment));
    if (!timed) line.words.clear();
    else if (!yrc && segment==s.size()) line.endMs=start;
}
}

Lines parseLyrics(View content,View title,Time* durationMs) {
    Lines result;
    if (durationMs) *durationMs=0;
    if (content.size()>maxBytes) return result;
    Time offset=0,length=0;
    size_t expanded=0;
    while (!content.empty() && result.size()<4096) {
        auto br=content.find_first_of(L"\r\n");
        auto row=trim(content.substr(0,br));
        content=br==View::npos?View{}:content.substr(br+1);
        if (!row.starts_with(L"[") || row.size()>4096) continue;
        if (row.size()>=5 && row.ends_with(L"]") && _wcsnicmp(row.data(),L"[ti:",4)==0) {
            if (title.empty()) title=trim(row.substr(4,row.size()-5));
            continue;
        }
        if (row.size()>=9 && row.ends_with(L"]") && _wcsnicmp(row.data(),L"[length:",8)==0) {
            // mm:ss[.fff]. Do not parse a second colon as fractional seconds.
            const auto value=trim(row.substr(8,row.size()-9));
            const auto seconds=value.substr(0,value.find_first_of(L".,"));
            const auto colon=seconds.find(L':');
            if (colon!=View::npos && colon==value.rfind(L':') && seconds.size()==colon+3) {
                const auto ms=stamp(value);
                if (ms>0) length=ms;
            }
            continue;
        }
        if (row.size()>=9 && _wcsnicmp(row.data(),L"[offset:",8)==0 && row.ends_with(L"]")) {
            auto value=trim(row.substr(8,row.size()-9));
            int sign=value.starts_with(L'-')?-1:1;
            if (value.starts_with(L'+') || sign<0) value.remove_prefix(1);
            const int n=number(value);
            if (n>=0 && n<=600000) offset=n*sign;
            continue;
        }
        std::vector<Time> times;
        bool yrc=false;
        Time start=0,duration=0;
        while (row.starts_with(L"[") && times.size()<32) {
            auto end=row.find(L']');
            if (end==View::npos) break;
            auto tag=trim(row.substr(1,end-1));
            start=stamp(tag);
            if (start<0) {
                if (!times.empty() || !interval(tag,start,duration)) break;
                yrc=true;
            }
            times.push_back(start);
            row=trim(row.substr(end+1));
            if (yrc) break;
        }
        if (times.empty()) continue;
        expanded+=row.size()*times.size();
        if (expanded>maxBytes) break;
        for (auto t:times) {
            Line line{t,duration?t+duration:0,{},{}};
            parseWords(line,row,yrc);
            if (line.words.size()>512) continue;
            // Title cards at zero can otherwise bury a simultaneous first
            // verse, or make a metadata-only YRC mask the full LRC.
            if (t==0 && line.words.empty() && !title.empty() &&
                lyric_detail::sameTitle(line.text,title)) continue;
            // A repeated enhanced-LRC cue reuses the first cue's word timings.
            if (t!=times.front() && !line.words.empty()) {
                auto shift=t-times.front();
                if (line.endMs) line.endMs+=shift;
                for (auto& w:line.words) {
                    w.startMs+=shift;
                    if (w.endMs) w.endMs+=shift;
                }
            }
            result.push_back(std::move(line));
        }
    }
    std::stable_sort(result.begin(),result.end(),[](auto& a,auto& b){
        if (a.startMs!=b.startMs) return a.startMs<b.startMs;
        return !a.text.empty() && b.text.empty();
    });
    result.erase(std::unique(result.begin(),result.end(),[](auto& a,auto& b){
        return a.startMs==b.startMs;
    }),result.end());
    for (size_t i=0;i<result.size();++i) {
        auto& l=result[i];
        if (l.endMs<=l.startMs)
            l.endMs=i+1<result.size()?result[i+1].startMs:l.startMs+5000;
        Time last=l.startMs;
        bool valid=true;
        for (auto& w:l.words) {
            if (!w.endMs) w.endMs=l.endMs;
            if (w.startMs<last || w.startMs>=w.endMs) valid=false;
            last=w.startMs;
        }
        if (!valid) l.words.clear();
    }
    // Empty timestamps delimit instrumental breaks without creating visible rows.
    std::erase_if(result,[](const auto& line){return line.text.empty();});
    // The file-level offset tag can also occur after the last lyric.
    if (offset) for (auto& l:result) {
        l.startMs=std::max<Time>(0,l.startMs-offset);
        l.endMs=std::max<Time>(1,l.endMs-offset);
        for (auto& w:l.words) {
            w.startMs=std::max<Time>(0,w.startMs-offset);
            w.endMs=std::max<Time>(1,w.endMs-offset);
        }
    }
    if (durationMs && !result.empty() && length>result.back().startMs) *durationMs=length;
    return result;
}

namespace {
Lines readFile(const fs::path& path,View title,Time& length) {
    std::error_code ec;
    if (!fs::is_regular_file(path,ec)) return {};
    auto n=fs::file_size(path,ec);
    if (ec || !n || n>maxBytes) return {};
    std::ifstream file(path,std::ios::binary);
    std::string bytes(static_cast<size_t>(n),'\0');
    if (!file.read(bytes.data(),static_cast<std::streamsize>(n))) return {};
    std::wstring text;
    if (bytes.starts_with("\xff\xfe") || bytes.starts_with("\xfe\xff")) {
        if (n%2) return {};
        bool be=bytes[0]=='\xfe';
        for (size_t i=2;i<n;i+=2) {
            auto a=static_cast<unsigned char>(bytes[i+be]);
            auto b=static_cast<unsigned char>(bytes[i+!be]);
            text.push_back(static_cast<wchar_t>(a+(b<<8)));
        }
        if (!text.empty() && !WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),
                static_cast<int>(text.size()),nullptr,0,nullptr,nullptr)) return {};
    } else {
        text.resize(bytes.size());
        auto chars=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data(),static_cast<int>(n),
                                     text.data(),static_cast<int>(n));
        if (!chars) return {};
        text.resize(chars);
    }
    if (text.find(L'\0')!=std::wstring::npos) return {};
    return parseLyrics(text,title,&length);
}

Lines inFolder(const Track& t,const fs::path& dir,Time& length) {
    for (auto stem : {t.artist+L" - "+t.title,t.title}) {
        if (stem.size()>240) continue;
        for (auto& c:stem) if (c<32 || wcschr(L"\\/:*?\"<>|",c)) c=L'_';
        for (auto ext : {L".yrc",L".lrc"}) {
            auto lines=readFile(dir/(stem+ext),t.title,length);
            if (!lines.empty()) return lines;
        }
    }
    return {};
}

Lines local(const Track& t,const fs::path& folder,Time& length) {
    if(!folder.empty()){
        auto lines=inFolder(t,folder,length);
        if(!lines.empty())return lines;
    }
    wchar_t exe[32768];
    auto count=GetModuleFileNameW(nullptr,exe,static_cast<DWORD>(std::size(exe)));
    if (!count || count>=std::size(exe)) return {};
    return inFolder(t,fs::path(exe).parent_path()/L"lyrics",length);
}

struct Http {
    HINTERNET handle;
    Http(HINTERNET h):handle(h) { winrt::check_bool(handle!=nullptr); }
    ~Http() { WinHttpCloseHandle(handle); }
    Http(const Http&)=delete;
};

struct Job {
    Track track;
    fs::path path,folder;
    bool online;
    uint64_t token;
};
struct Request {
    const std::atomic<uint64_t>& generation;
    uint64_t token;
    ULONGLONG deadline=GetTickCount64()+10000;
    void check() const {
        if (generation!=token || GetTickCount64()>deadline) throw winrt::hresult_canceled();
    }
    JsonObject json(const std::wstring& path) const {
        check();
        Http session=WinHttpOpen(L"LumaTiles/0.1.0",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0);
        winrt::check_bool(WinHttpSetTimeouts(session.handle,2000,3000,3000,3500));
        Http conn=WinHttpConnect(session.handle,L"music.163.com",INTERNET_DEFAULT_HTTPS_PORT,0);
        Http req=WinHttpOpenRequest(conn.handle,L"GET",path.c_str(),nullptr,WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE|WINHTTP_FLAG_REFRESH);
        DWORD disable=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION;
        winrt::check_bool(WinHttpSetOption(req.handle,WINHTTP_OPTION_DISABLE_FEATURE,&disable,sizeof(disable)));
        check();
        winrt::check_bool(WinHttpSendRequest(req.handle,WINHTTP_NO_ADDITIONAL_HEADERS,0,
                                             WINHTTP_NO_REQUEST_DATA,0,0,0));
        winrt::check_bool(WinHttpReceiveResponse(req.handle,nullptr));
        DWORD code=0,len=sizeof(code);
        winrt::check_bool(WinHttpQueryHeaders(req.handle,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,&code,&len,WINHTTP_NO_HEADER_INDEX));
        if (code!=200) throw winrt::hresult_error(E_FAIL);
        std::string data;
        char buf[8192];
        DWORD n=0;
        do {
            check();
            winrt::check_bool(WinHttpReadData(req.handle,buf,sizeof(buf),&n));
            if (data.size()+n>maxBytes) throw winrt::hresult_error(E_FAIL);
            data.append(buf,n);
        } while (n);
        auto root=JsonObject::Parse(winrt::to_hstring(data));
        if (root.GetNamedNumber(L"code",0)!=200) throw winrt::hresult_error(E_FAIL);
        return root;
    }
};

// Fold orthographic variants only. In particular never discard the title's
// parentheses, which distinguish live recordings, covers and remixes.
std::wstring normalized(View source) {
    std::wstring s;
    for (wchar_t c:source) {
        if (c>=0xff01 && c<=0xff5e) c=static_cast<wchar_t>(c-0xfee0);
        if (c<=32 || c==0x3000 || c==0xa0 || c==0x200b || c==0xfeff) continue;
        if (c==L'’' || c==L'‘') c=L'\'';
        if (c==L'–' || c==L'—' || c==L'‑') c=L'-';
        if (c>=L'A' && c<=L'Z') c=static_cast<wchar_t>(c+32);
        s+=c;
    }
    return s;
}
bool equalName(View a,View b) {
    return !a.empty() && !b.empty() && CompareStringOrdinal(a.data(),static_cast<int>(a.size()),
        b.data(),static_cast<int>(b.size()),TRUE)==CSTR_EQUAL;
}
std::vector<View> aliases(View name) {
    std::vector<View> out{name};
    auto left=name.find(L'(');
    if (left>0 && left!=View::npos && name.ends_with(L')')) {
        auto alias=name.substr(left+1,name.size()-left-2);
        if (alias==L"live" || alias==L"remix" || alias==L"cover" || alias==L"现场" ||
            alias==L"翻唱" || alias.starts_with(L"原唱")) return out;
        out.push_back(name.substr(0,left));
        if (alias.size()>=2 && alias.find_first_of(L"()/,&")==View::npos) out.push_back(alias);
    }
    return out;
}
}

namespace lyric_detail {
bool sameTitle(View a,View b) {
    return equalName(normalized(a),normalized(b));
}
bool matchesArtist(View credit,View artist) {
    auto list=normalized(credit), name=normalized(artist);
    if (equalName(list,name)) return true;
    const auto candidates=aliases(name);
    for (View token:{L"feat.",L"ft."}) {
        auto i=list.find(token);
        if (i!=View::npos && i>0) list.replace(i,token.size(),L"/");
    }
    View rest=list;
    while (!rest.empty()) {
        auto sep=rest.find_first_of(L"/、,;&");
        const auto creditedNames=aliases(rest.substr(0,sep));
        for (size_t a=0;a<creditedNames.size();++a) {
            for (size_t b=0;b<candidates.size();++b) {
                // Do not match two unrelated stage names solely by a shared
                // qualifier such as a label or a band's name in parentheses.
                if (!(a==2 && b==2) && equalName(creditedNames[a],candidates[b])) return true;
            }
        }
        if (sep==View::npos) break;
        rest.remove_prefix(sep+1);
    }
    return false;
}
}

namespace {
bool credited(View credit,const JsonObject& artist) {
    if (lyric_detail::matchesArtist(credit,artist.GetNamedString(L"name",L""))) return true;
    for (auto key:{L"alias",L"alia",L"transNames",L"transName"}) {
        auto info=artist.GetNamedValue(key,nullptr);
        if (!info) continue;
        if (info.ValueType()==JsonValueType::String && lyric_detail::matchesArtist(credit,info.GetString()))
            return true;
        if (info.ValueType()!=JsonValueType::Array) continue;
        auto list=info.GetArray();
        for (unsigned i=0;i<list.Size() && i<12;++i) {
            auto item=list.GetAt(i);
            if (item.ValueType()==JsonValueType::String && lyric_detail::matchesArtist(credit,item.GetString()))
                return true;
        }
    }
    return false;
}

int64_t chooseTrack(const Track& t,const JsonObject& root,Time* durationMs) {
    if (durationMs) *durationMs=0;
    auto result=root.GetNamedObject(L"result",nullptr);
    if (!result) return 0;
    auto songs=result.GetNamedArray(L"songs",nullptr);
    if (!songs) return 0;
    int64_t best=0;
    double score=1e9;
    for (uint32_t i=0;i<songs.Size() && i<10;++i) {
        auto song=songs.GetObjectAt(i);
        if (!lyric_detail::sameTitle(t.title,song.GetNamedString(L"name",L""))) continue;
        auto artists=song.GetNamedArray(L"artists",nullptr);
        if (!artists) continue;
        bool found=false;
        for (uint32_t a=0;a<artists.Size() && a<32;++a) {
            if (credited(t.artist,artists.GetObjectAt(a))) {
                found=true; break;
            }
        }
        if (!found) continue;
        const auto id=song.GetNamedNumber(L"id",0);
        if (!(id>0 && id<9e15) || std::floor(id)!=id) continue;
        const auto length=song.GetNamedValue(L"duration",nullptr);
        const double ms=length && length.ValueType()==JsonValueType::Number ? length.GetNumber() : 0;
        double diff=0;
        if (t.durationMs>0) {
            diff=ms>0 ? std::abs(ms-static_cast<double>(t.durationMs)) : 4500;
            if (diff>4500) continue;
        }
        auto album=song.GetNamedObject(L"album",nullptr);
        if (!t.album.empty() && album &&
            lyric_detail::sameTitle(t.album,album.GetNamedString(L"name",L""))) diff-=2000;
        if (diff<score) {
            best=static_cast<int64_t>(id);
            score=diff;
            if (durationMs)
                *durationMs=ms>0 && ms<=maxTime && std::floor(ms)==ms ? static_cast<Time>(ms) : 0;
        }
    }
    return best;
}

Lines fetch(const Track& t,const Request& request,Time& length) {
    auto query=winrt::Windows::Foundation::Uri::EscapeComponent(t.title+L" "+t.artist);
    auto root=request.json(L"/api/search/get/web?type=1&offset=0&limit=10&s="+std::wstring(query));
    auto best=chooseTrack(t,root,&length);
    if (!best) return {};
    auto response=request.json(L"/api/song/lyric/v1?id="+std::to_wstring(best)+
        L"&cp=false&lv=0&tv=0&kv=0&rv=0&yv=0&ytv=0&yrv=0");
    if (response.GetNamedBoolean(L"nolyric",false) || response.GetNamedBoolean(L"uncollected",false)) return {};
    for (auto key:{L"yrc",L"lrc"}) {
        auto section=response.GetNamedObject(key,nullptr);
        if (!section) continue;
        auto lines=parseLyrics(section.GetNamedString(L"lyric",L""),t.title,length?nullptr:&length);
        if (!lines.empty()) return lines;
    }
    return {};
}
}

int64_t lyric_detail::matchSearch(const Track& t,View json,Time* durationMs) {
    return chooseTrack(t,JsonObject::Parse(winrt::hstring(json)),durationMs);
}

// At most one lookup is in flight and one newer job is queued. The worker owns
// its state until the last bounded request finishes. Closing the desktop need
// not wait for DNS and cannot leave a callback pointing at the window.
struct Lyrics::Worker {
    std::atomic<uint64_t> generation{0};
    std::mutex mutex;
    std::optional<Job> pending;
    std::condition_variable wake;
    std::thread thread;
    bool closing=false;
    bool loading=false;
    Time duration=0;
    std::wstring label;
    std::shared_ptr<const Lines> result;

    void run() {
        // Keep one apartment alive across lookups. Repeated teardown invalidates
        // cached WinRT factories when this is the process's only COM thread.
        struct Apartment {
            bool ready=false;
            ~Apartment() { if (ready) winrt::uninit_apartment(); }
        } apartment;
        for (;;) {
            Job job;
            {
                std::unique_lock lock(mutex);
                wake.wait(lock,[&]{return closing || pending.has_value();});
                if (closing) return;
                job=std::move(*pending);
                pending.reset();
            }
            std::shared_ptr<const Lines> parsed;
            std::wstring message;
            Time length=0;
            bool remote=false;
            try {
                auto& t=job.track;
                auto lines=job.path.empty()?local(t,job.folder,length):readFile(job.path,t.title,length);
                if (!lines.empty()) message=L"本地歌词";
                else if (!job.path.empty()) message=L"所选文件没有可读的同步歌词";
                else if (!t.netease || t.demo) message=L"未找到本地歌词";
                else if (!job.online) message=L"未找到本地歌词 · 在线已关";
                else if (trim(t.artist).empty()) message=L"歌手信息缺失";
                else if (t.artist.size()>160 || t.title.size()>240)
                    message=L"歌曲信息不足";
                else {
                    remote=true;
                    if (!apartment.ready) {
                        winrt::init_apartment(winrt::apartment_type::multi_threaded);
                        apartment.ready=true;
                    }
                    lines=fetch(t,Request{generation,job.token},length);
                    message=lines.empty()?L"未匹配到同步歌词":L"网易云歌词";
                }
                if (!lines.empty()) {
                    const auto timed=std::any_of(lines.begin(),lines.end(),[](auto& l){return !l.words.empty();});
                    message+=timed ? L" · 逐字" : L" · 逐行";
                    parsed=std::make_shared<const Lines>(std::move(lines));
                }
            } catch (...) {
                message=remote?L"网易云歌词暂不可用":L"本地歌词读取失败";
            }
            std::lock_guard lock(mutex);
            if (job.token==generation) {
                loading=false;
                duration=length;
                result=std::move(parsed);
                label=std::move(message);
            }
        }
    }
};

Lyrics::Lyrics():worker(std::make_shared<Worker>()) {}
Lyrics::~Lyrics() {
    {
        std::lock_guard lock(worker->mutex);
        ++worker->generation;
        worker->closing=true;
        worker->pending.reset();
    }
    worker->wake.notify_one();
    auto& thread=worker->thread;
    if (thread.joinable()) {
        if (WaitForSingleObject(thread.native_handle(),80)==WAIT_OBJECT_0) thread.join();
        else thread.detach();
    }
}

void Lyrics::request(const Track& track,bool allowOnline,const fs::path& localFile,const fs::path& lyricsFolder) {
    std::lock_guard lock(worker->mutex);
    const auto token=++worker->generation;
    worker->duration=0;
    worker->result.reset();
    if (track.title.empty() && localFile.empty()) {
        worker->loading=false;
        worker->pending.reset();
        worker->label.clear();
        return;
    }
    worker->loading=true;
    worker->pending=Job{track,localFile,lyricsFolder,allowOnline,token};
    worker->pending->track.cover.reset();
    worker->label=L"正在匹配歌词";
    if (!worker->thread.joinable()) {
        try {
            worker->thread=std::thread([w=worker]{w->run();});
        } catch (...) {
            worker->loading=false;
            worker->pending.reset();
            worker->label=L"歌词加载失败";
        }
    }
    worker->wake.notify_one();
}

bool Lyrics::pending() {
    std::lock_guard lock(worker->mutex);
    return worker->loading;
}

int64_t Lyrics::durationMs() {
    std::lock_guard lock(worker->mutex);
    return worker->duration;
}

std::shared_ptr<const Lines> Lyrics::snapshot() {
    std::lock_guard lock(worker->mutex);
    return worker->result;
}

std::wstring Lyrics::status() {
    std::lock_guard lock(worker->mutex);
    return worker->label;
}
}

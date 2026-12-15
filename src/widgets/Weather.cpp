#include "App.h"
#include <winrt/base.h>
#include <thread>
#include <type_traits>

namespace widgets {
namespace {
using namespace std::chrono_literals;
constexpr int weatherId=int(Kind::Weather);
// Each finite I/O job owns only its input and promise. Discarding a previous
// future drops its result, so a slow reply cannot overwrite a new selection.
template<class F> auto background(F work){
    using Result=std::invoke_result_t<F>;
    std::packaged_task<Result()> task([work=std::move(work)]{
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        struct Apartment { ~Apartment(){winrt::uninit_apartment();} } scope;
        return work();
    });
    auto result=task.get_future();
    std::thread(std::move(task)).detach();
    return result;
}
bool showing(const App& app){
    auto& card=app.cards[weatherId];
    return app.awake && app.state.slots[weatherId].visible && !app.locked && card.monitor!=app.fullscreen;
}
bool ready(auto& f){return f.valid() && f.wait_for(0ms)==std::future_status::ready;}
void arm(App& app,UINT delay){
    KillTimer(app.root(),forecastTimer);
    if(delay && showing(app))SetTimer(app.root(),forecastTimer,delay,nullptr);
}
}

void WeatherController::start(App& app){
    auto& v=app.cards[weatherId].view.weather;
    if(app.preview){
        // Only --test --preview in a private data directory uses a fixture.
        v.city=L"杭州";v.valid=true;v.temp=19;v.high=23;v.low=13;v.code=2;
        v.hours={{{16,19,2,true},{17,18,1,true},{18,17,0,false},
                  {19,16,1,false},{20,16,3,false},{21,15,61,false}}};
    }else if(deferRefresh)v.city=app.state.city;
}

void WeatherController::sync(App& app){
    if(app.preview || !showing(app)){
        // Dismiss obsolete searches. Reopening the card must never surprise
        // the user with an old selection menu or silently change their city.
        if(search.valid()){
            search={};searchOwner=nullptr;
            app.cards[weatherId].view.weather.loading=false;
            app.notifyPreferences();
        }
        arm(app,0);
        return;
    }
    if(!idle()){arm(app,150);return;}
    if(app.state.city.empty() || deferRefresh){arm(app,0);return;}
    auto wait=std::chrono::duration_cast<std::chrono::milliseconds>(due-Clock::now());
    if(wait<=0ms)update(app);
    else arm(app,UINT(wait.count()+1));
}

void WeatherController::update(App& app){
    if(!showing(app) || app.preview || !idle() || app.state.city.empty())return;
    auto& card=app.cards[weatherId];
    auto& v=card.view.weather;
    const double lat=app.state.latitude,lon=app.state.longitude;
    if(Clock::now()-updated>2h)v.valid=false;
    v.city=app.state.city;
    v.error.clear();
    card.dirty=true;
    try{
        fetch=background([lat,lon]{return forecast::fetch(lat,lon);});
        v.loading=true;
        arm(app,150);
    }catch(...){
        v.loading=false;v.error=L"更新失败";
        due=Clock::now()+5min;
        arm(app,300000);
    }
    app.notifyPreferences();
}

void WeatherController::matches(App& app,std::vector<City> results,HWND owner){
    auto& card=app.cards[weatherId];
    auto& v=card.view.weather;
    if(results.empty()){v.error=L"未找到该城市";return;}
    int selected=0;
    if(results.size()>1){
        POINT anchor{card.pos.x+card.layout.w/2,card.pos.y+card.layout.h/2};
        if(owner){
            // Search completes asynchronously. Never take focus back from
            // another app or pop up on the desktop after settings closed.
            RECT bounds{};
            if(!IsWindow(owner) || GetWindowThreadProcessId(owner,nullptr)!=GetCurrentThreadId() ||
               !IsWindowVisible(owner) || IsIconic(owner) || owner!=GetForegroundWindow() ||
               !GetWindowRect(owner,&bounds)){
                v.error=L"请重新选城";
                return;
            }
            anchor={(bounds.left+bounds.right)/2,(bounds.top+bounds.bottom)/2};
        }else owner=card.hwnd;
        HMENU menu=CreatePopupMenu();
        if(!menu)return;
        int n=0;
        for(auto& item:results){
            std::wstring label=item.name;
            if(!item.region.empty())label+=L"  ·  "+item.region;
            std::replace(label.begin(),label.end(),L'&',L'＆');
            ++n;
            label+=L" (&"+std::to_wstring(n)+L")";
            AppendMenuW(menu,MF_STRING,n,label.c_str());
        }
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(menu,MF_STRING,100,L"取消");
        app.modal=true;
        if(owner==card.hwnd)SetForegroundWindow(owner);
        int chosen=TrackPopupMenuEx(menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON|TPM_CENTERALIGN,
            anchor.x,anchor.y,owner,nullptr);
        DestroyMenu(menu);
        app.modal=false;
        if(chosen<1 || chosen>n || !IsWindow(owner) || !showing(app))return;
        selected=chosen-1;
    }
    const auto& c=results[selected];
    app.state.city=c.name;
    app.state.latitude=c.lat;
    app.state.longitude=c.lon;
    deferRefresh=false;
    v={};
    due={};
    app.save();
}

void WeatherController::poll(App& app){
    if(!showing(app)){arm(app,0);return;}
    auto& c=app.cards[weatherId];
    auto& v=c.view.weather;
    if(ready(search) && !c.held){
        v.loading=false;
        HWND owner=std::exchange(searchOwner,nullptr);
        try{matches(app,search.get(),owner);}
        catch(...){v.error=L"城市查询失败";}
        c.dirty=true;
        app.notifyPreferences();
    }
    if(ready(fetch)){
        try{
            auto latest=fetch.get();
            latest.city=v.city;
            v=std::move(latest);
            updated=Clock::now();
            // Refresh at half-hour boundaries so the first hourly forecast
            // stays in the future when the clock advances.
            SYSTEMTIME now{};GetSystemTime(&now);
            due=updated+std::chrono::minutes(30-now.wMinute%30)-std::chrono::seconds(now.wSecond)+5s;
        }catch(...){
            v.loading=false;
            if(Clock::now()-updated>2h)v.valid=false;
            v.error=L"更新失败";
            due=Clock::now()+5min;
        }
        c.dirty=true;
        app.notifyPreferences();
    }
    sync(app);
}

void WeatherController::command(App& app,int action,HWND owner){
    auto& c=app.cards[weatherId];
    auto& v=c.view.weather;
    if(action==WeatherInfo){
        ShellExecuteW(owner?owner:c.hwnd,L"open",L"https://open-meteo.com/",nullptr,nullptr,SW_SHOWNORMAL);
        return;
    }
    if(action==ChooseCity){
        if(!showing(app))return;
        std::wstring text=app.state.city;
        app.modal=true;
        bool ok=editCity(owner?owner:c.hwnd,text);
        app.modal=false;
        c.over=false;c.view.hovered=None;c.dirty=true;
        if(!ok || !showing(app))return;
        try{
            search=background([name=std::move(text)]{return forecast::search(name);});
            searchOwner=owner;
            fetch={};
            v.loading=true;v.error.clear();
            arm(app,150);
        }catch(...){v.error=L"城市查询失败";}
        app.notifyPreferences();
    }else if(action==ClearCity){
        search={};searchOwner=nullptr;fetch={};
        v={};c.dirty=true;due={};updated={};
        if(!app.state.city.empty()){
            app.state.city.clear();
            app.state.latitude=app.state.longitude=0;
            app.save();
        }else app.notifyPreferences();
        sync(app);
    }else if(action==UpdateWeather){
        deferRefresh=false;
        update(app);
    }
}
} // namespace widgets

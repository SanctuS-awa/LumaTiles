#include "App.h"
#include <winrt/base.h>
#include <thread>
#include <type_traits>

namespace widgets {
namespace {
using namespace std::chrono_literals;
struct CityFields {std::wstring& name; double& lat; double& lon;};
CityFields location(App& app,int index){
    auto& s=app.state;
    if(index<cardCount)return {s.city,s.latitude,s.longitude};
    auto& extra=s.extras.at(index-cardCount);
    return {extra.city,extra.latitude,extra.longitude};
}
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
bool showing(const App& app,int index){
    auto& card=app.cards[index];
    return app.awake && !app.state.desktopHidden && app.state.slot(index).visible && !app.locked && card.monitor!=app.fullscreen;
}
bool ready(auto& f){return f.valid() && f.wait_for(0ms)==std::future_status::ready;}
void arm(App& app,int index,UINT delay){
    KillTimer(app.cards[index].hwnd,forecastTimer);
    if(delay && showing(app,index))SetTimer(app.cards[index].hwnd,forecastTimer,delay,nullptr);
}
}

void WeatherController::start(App& app){
    auto& v=app.cards[index].view.weather;
    if(app.preview){
        // Only --test --preview in a private data directory uses a fixture.
        v.city=L"杭州";v.valid=true;v.temp=19;v.high=23;v.low=13;v.code=2;
        v.feelsLike=18;v.humidity=68;v.windKph=12;
        v.sunrise=6*60;v.sunset=18*60;v.localMinute=15*60;
        if(index>=cardCount)v.code=63;
        v.hours={{{16,19,2,true},{17,18,1,true},{18,17,0,false},
                  {19,16,1,false},{20,16,3,false},{21,15,61,false}}};
        // Private window proofs use the same forecast -> shader mapping
        // as live cards. These names have no special meaning in normal use.
        if(app.test&&index>=cardCount){
            const auto& key=location(app,index).name;
            if(key.size()==11&&key.starts_with(L"LumaProof:")&&key.back()>=L'1'&&key.back()<=L'9'){
                struct Proof {int code,temp,high,low,hour;std::array<int,6> codes;};
                static constexpr Proof scenes[]={
                    {0,23,25,15,11,{0,0,0,1,1,2}},
                    {3,17,18,12,12,{3,3,3,2,2,3}},
                    {63,16,18,13,10,{63,65,63,61,61,3}},
                    {75,-2,1,-5,11,{75,73,73,71,71,3}},
                    {95,22,26,19,12,{95,95,65,63,61,3}},
                    {45,9,15,6,7,{45,45,45,3,2,1}},
                    {0,18,24,15,21,{0,0,1,1,0,0}},
                    {0,21,26,16,17,{0,0,1,1,0,0}},
                    {73,2,4,-2,13,{73,71,71,3,3,2}}
                };
                const auto& scene=scenes[key.back()-L'1'];
                v.day=scene.hour<18;v.code=scene.code;v.temp=scene.temp;
                v.feelsLike=scene.temp-1;
                v.localMinute=scene.hour*60+(key.back()==L'8'?49:0);
                v.high=scene.high;v.low=scene.low;
                for(int i=0;i<6;i++){
                    const int hour=(scene.hour+i+1)%24;
                    v.hours[i]={hour,scene.temp+(v.day?i/3:-i/2),scene.codes[i],hour>=6&&hour<18};
                }
            }
        }
    }else if(deferRefresh)v.city=location(app,index).name;
}

void WeatherController::sync(App& app){
    if(app.preview || !showing(app,index)){
        // Dismiss obsolete searches. Reopening the card must never surprise
        // the user with an old selection menu or silently change their city.
        if(search.valid()){
            search={};searchOwner=nullptr;
            app.cards[index].view.weather.loading=false;
            app.notifyPreferences();
        }
        arm(app,index,0);
        return;
    }
    if(!idle()){arm(app,index,150);return;}
    if(location(app,index).name.empty() || deferRefresh){arm(app,index,0);return;}
    auto wait=std::chrono::duration_cast<std::chrono::milliseconds>(due-Clock::now());
    if(wait<=0ms)update(app);
    else arm(app,index,UINT(wait.count()+1));
}

void WeatherController::update(App& app){
    if(!showing(app,index) || app.preview || !idle() || location(app,index).name.empty())return;
    auto& card=app.cards[index];
    auto& v=card.view.weather;
    const double lat=location(app,index).lat,lon=location(app,index).lon;
    if(Clock::now()-updated>2h && v.valid){v.valid=false;app.ambient(true);}
    v.city=location(app,index).name;
    v.error.clear();
    card.dirty=true;
    try{
        fetch=background([lat,lon]{return forecast::fetch(lat,lon);});
        v.loading=true;
        arm(app,index,150);
    }catch(...){
        v.loading=false;v.error=L"更新失败";
        due=Clock::now()+5min;
        arm(app,index,300000);
    }
    app.notifyPreferences();
}

void WeatherController::matches(App& app,std::vector<City> results,HWND owner){
    auto& card=app.cards[index];
    auto& v=card.view.weather;
    if(results.empty()){v.error=L"未找到该城市";return;}
    int selected=0;
    if(results.size()>1){
        // Never present a delayed city picker on the desktop after
        // Settings has closed or lost focus.
        RECT bounds{};
        if(!IsWindow(owner) || GetWindowThreadProcessId(owner,nullptr)!=GetCurrentThreadId() ||
           !IsWindowVisible(owner) || IsIconic(owner) || owner!=GetForegroundWindow() ||
           !GetWindowRect(owner,&bounds)){
            v.error=L"请在设置中重新选城";
            return;
        }
        POINT anchor{(bounds.left+bounds.right)/2,(bounds.top+bounds.bottom)/2};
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
        int chosen=TrackPopupMenuEx(menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON|TPM_CENTERALIGN,
            anchor.x,anchor.y,owner,nullptr);
        DestroyMenu(menu);
        app.modal=false;
        if(chosen<1 || chosen>n || !IsWindow(owner) || !showing(app,index))return;
        selected=chosen-1;
    }
    const auto& c=results[selected];
    const int group=app.state.groupOf(index);
    if(group>=0)for(int other:app.state.stacks[group].members){
        if(index!=other&&CompareStringOrdinal(c.name.c_str(),-1,app.state.cityAt(other).c_str(),-1,TRUE)==CSTR_EQUAL){
            v.error=L"其他天气卡片已选用此城市";
            if(app.editing)app.library.message(v.error);
            return;
        }
    }
    location(app,index).name=c.name;
    location(app,index).lat=c.lat;
    location(app,index).lon=c.lon;
    deferRefresh=false;
    v={};
    app.ambient(true);
    due={};
    app.save();
}

void WeatherController::poll(App& app){
    if(!showing(app,index)){arm(app,index,0);return;}
    auto& c=app.cards[index];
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
        app.ambient(true);
        app.notifyPreferences();
    }
    sync(app);
}

void WeatherController::command(App& app,int action,HWND owner){
    auto& c=app.cards[index];
    auto& v=c.view.weather;
    if(action==WeatherInfo){
        ShellExecuteW(owner?owner:c.hwnd,L"open",L"https://open-meteo.com/",nullptr,nullptr,SW_SHOWNORMAL);
        return;
    }
    if(action==ChooseCity){
        if(!showing(app,index)||!IsWindow(owner))return;
        std::wstring text=location(app,index).name;
        app.modal=true;
        bool ok=editCity(owner,text);
        app.modal=false;
        c.over=false;c.view.hovered=None;c.dirty=true;
        if(!ok || !showing(app,index))return;
        try{
            search=background([name=std::move(text)]{return forecast::search(name);});
            searchOwner=owner;
            fetch={};
            v.loading=true;v.error.clear();
            arm(app,index,150);
        }catch(...){v.error=L"城市查询失败";}
        app.notifyPreferences();
    }else if(action==ClearCity){
        search={};searchOwner=nullptr;fetch={};
        v={};c.dirty=true;due={};updated={};
        app.ambient(true);
        if(!location(app,index).name.empty()){
            location(app,index).name.clear();
            location(app,index).lat=location(app,index).lon=0;
            app.save();
        }else app.notifyPreferences();
        sync(app);
    }else if(action==UpdateWeather){
        deferRefresh=false;
        update(app);
    }
}
} // namespace widgets

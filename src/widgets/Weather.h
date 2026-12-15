#pragma once
#include "Widgets.h"
#include <chrono>
#include <future>
#include <string_view>
#include <utility>

namespace widgets {
struct App;
struct City {
    std::wstring name, region;
    double lat=0, lon=0;
};
namespace forecast {
    std::vector<City> parseCities(std::wstring_view json);
    WeatherView parseWeather(std::wstring_view json);
    std::vector<City> search(const std::wstring& name);
    WeatherView fetch(double lat,double lon);
}

struct WeatherController {
    int index=int(Kind::Weather);
    bool deferRefresh=false; // Launch option only. Never changes the saved city.
    void start(App& app);
    bool idle()const {return !search.valid() && !fetch.valid();}
    void sync(App& app);
    void poll(App& app);
    void command(App& app,int action,HWND owner=nullptr);
private:
    using Clock=std::chrono::steady_clock;
    std::future<std::vector<City>> search;
    HWND searchOwner{};
    std::future<WeatherView> fetch;
    Clock::time_point due{},updated{};
    void update(App& app);
    void matches(App& app,std::vector<City> results,HWND owner);
};
} // namespace widgets

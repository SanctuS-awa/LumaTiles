#include "Weather.h"
#include <winrt/base.h>
#include <cstdio>
using namespace widgets;
int main(int argc,char** argv){
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    try{
        if(argc>1 && std::string_view(argv[1])=="--live"){
            const auto found=forecast::search(L"杭州");
            if(found.empty() || found[0].name!=L"杭州" || found[0].lat<29 || found[0].lat>31)return 7;
            const auto v=forecast::fetch(found[0].lat,found[0].lon);
            if(!v.valid || v.low>v.high || v.sunrise<0 || v.sunset<=v.sunrise)return 8;
            if(!v.feelsLike||!v.humidity||!v.windKph)return 13;
            std::printf("Public Hangzhou test: %zu results, current + apparent temperature + humidity + wind + daily range + solar times + %zu forecast hours\n",found.size(),v.hours.size());
            return 0;
        }
        const auto found=forecast::parseCities(LR"({"results":[
            {"name":"杭州","latitude":30.2,"longitude":120.1,"admin1":"浙江","country":"中国"},
            {"name":"Invalid","latitude":-92,"longitude":7},
            {"name":"Other","latitude":0,"longitude":0}]})");
        if(found.size()!=2||found[0].name!=L"杭州"||found[0].region!=L"浙江 · 中国")return 1;
        if(!forecast::parseCities(L"{}").empty())return 2;
        const std::wstring sample=LR"({
            "current":{"time":"2026-12-31T22:15","temperature_2m":-1.7,"weather_code":71,"is_day":0},
            "daily":{"time":["2026-12-31","2027-01-01"],"temperature_2m_max":[1,3],"temperature_2m_min":[-4,-3]},
            "hourly":{"time":["2026-12-31T22:00","2026-12-31T23:00","2027-01-01T00:00",
                "2027-01-01T01:00","2027-01-01T02:00","2027-01-01T03:00","2027-01-01T04:00"],
              "temperature_2m":[-1,-2.6,-2,-3,-2,-1,0],"weather_code":[71,71,71,2,2,1,0],"is_day":[0,0,0,0,0,0,0]}})";
        const auto v=forecast::parseWeather(sample);
        if(!v.valid||v.day||v.temp!=-2||v.high!=1||v.low!=-4||v.hours[0].temp!=-3||
           v.hours[1].hour!=0 || v.hours[5].hour!=4 || v.hours[0].code!=71)return 3;
        if(v.localMinute!=22*60+15||v.sunrise!=-1||v.sunset!=-1)return 10;
        if(v.feelsLike||v.humidity||v.windKph)return 14;
        auto current=[&](const wchar_t* fields){
            auto body=sample;
            body.insert(body.find(L"\"weather_code\""),fields);
            return forecast::parseWeather(body);
        };
        const auto metrics=current(LR"("apparent_temperature":-4.9,"relative_humidity_2m":100,"wind_speed_10m":0,)");
        if(metrics.feelsLike!=-5||metrics.humidity!=100||metrics.windKph!=0)return 15;
        const auto gaps=current(LR"("apparent_temperature":null,"relative_humidity_2m":101,"wind_speed_10m":"bad",)");
        if(!gaps.valid||gaps.feelsLike||gaps.humidity||gaps.windKph)return 16;
        auto withSun=[&](const wchar_t* fields){
            auto body=sample;
            body.insert(body.find(L"\"temperature_2m_max\""),fields);
            return forecast::parseWeather(body);
        };
        auto light=withSun(LR"("sunrise":["2026-12-31T07:04"],"sunset":["2026-12-31T17:21"],)");
        if(light.sunrise!=7*60+4||light.sunset!=17*60+21)return 11;
        auto polar=withSun(LR"("sunrise":[null],"sunset":["2026-12-31T24:60"],)");
        if(!polar.valid||polar.day||polar.sunrise!=-1||polar.sunset!=-1)return 12;
        try{forecast::parseWeather(LR"({"current":{"temperature_2m":null}})");return 4;}catch(...){}
        try{forecast::fetch(92,0);return 5;}catch(...){}
        std::puts("Weather parsing, invalid data and local midnight rollover passed");
    }catch(const winrt::hresult_error& err){
        std::printf("Weather HRESULT %08X\n",unsigned(err.code().value));return 6;
    }catch(...){std::puts("Weather data unavailable");return 9;}
    winrt::uninit_apartment();
    return 0;
}

#include "Weather.h"
#include <winhttp.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <algorithm>
#include <cmath>
#include <format>
#include <stdexcept>
#include <string>

namespace widgets::forecast {
using namespace winrt::Windows::Data::Json;
namespace {
void require(bool ok){
    if(!ok)throw std::runtime_error("Weather service unavailable");
}
struct Http {
    HINTERNET value;
    explicit Http(HINTERNET h):value(h){require(h!=nullptr);}
    Http(const Http&)=delete;
    ~Http(){WinHttpCloseHandle(value);}
};
std::wstring get(const wchar_t* host,const std::wstring& path){
    Http session(WinHttpOpen(L"LumaTiles/0.2.0",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
    require(WinHttpSetTimeouts(session.value,4500,5500,5500,8000));
    Http conn(WinHttpConnect(session.value,host,INTERNET_DEFAULT_HTTPS_PORT,0));
    Http query(WinHttpOpenRequest(conn.value,L"GET",path.c_str(),nullptr,WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE|WINHTTP_FLAG_REFRESH));
    DWORD disable=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_COOKIES;
    require(WinHttpSetOption(query.value,WINHTTP_OPTION_DISABLE_FEATURE,&disable,sizeof(disable)));
    require(WinHttpSendRequest(query.value,WINHTTP_NO_ADDITIONAL_HEADERS,0,WINHTTP_NO_REQUEST_DATA,0,0,0));
    require(WinHttpReceiveResponse(query.value,nullptr));
    DWORD status=0,len=sizeof(status);
    require(WinHttpQueryHeaders(query.value,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,&status,&len,WINHTTP_NO_HEADER_INDEX) && status==200);
    std::string bytes;
    char block[4096];
    DWORD n=0;
    do{
        require(WinHttpReadData(query.value,block,sizeof(block),&n));
        require(bytes.size()+n<=128*1024);
        bytes.append(block,n);
    }while(n);
    return std::wstring(winrt::to_hstring(bytes));
}
bool validText(const std::wstring& s,size_t limit){
    return !s.empty() && s.size()<=limit && std::none_of(s.begin(),s.end(),[](wchar_t c){
        return c<32 || c==0x2028 || c==0x2029 || c==0x202e;
    });
}
int integer(double value,int lo,int hi){
    require(std::isfinite(value) && value>=lo && value<=hi);
    return int(std::round(value));
}
int temp(double d){return integer(d,-120,75);}
int code(double d){return integer(d,0,99);}
bool daylight(double d){return integer(d,0,1)==1;}
int minuteOfDay(std::wstring_view t){
    require(t.size()==16 && t[10]==L'T' && t[13]==L':' &&
            t[11]>=L'0' && t[11]<=L'2' && t[12]>=L'0' && t[12]<=L'9' &&
            t[14]>=L'0' && t[14]<=L'5' && t[15]>=L'0' && t[15]<=L'9');
    int h=(t[11]-L'0')*10+t[12]-L'0';
    require(h<24);
    return h*60+(t[14]-L'0')*10+t[15]-L'0';
}
int sunTime(const JsonObject& daily,const wchar_t* name,unsigned index,std::wstring_view stamp){
    // A missing crossing (e.g. polar night) is not a failed forecast.
    if(!daily.HasKey(name))return -1;
    try{
        const auto value=daily.GetNamedArray(name).GetStringAt(index);
        if(std::wstring_view(value).substr(0,10)==stamp.substr(0,10))return minuteOfDay(value);
    }catch(const winrt::hresult_error&){}catch(const std::runtime_error&){}
    return -1;
}
}

std::vector<City> parseCities(std::wstring_view json){
    auto root=JsonObject::Parse(winrt::hstring(json));
    std::vector<City> out;
    if(!root.HasKey(L"results"))return out;
    auto results=root.GetNamedArray(L"results");
    for(unsigned i=0;i<results.Size()&&i<6;++i){
        auto place=results.GetObjectAt(i);
        City c;
        c.name=place.GetNamedString(L"name");
        c.lat=place.GetNamedNumber(L"latitude");
        c.lon=place.GetNamedNumber(L"longitude");
        if(!validText(c.name,48)||!(std::abs(c.lat)<=90 && std::abs(c.lon)<=180))continue;
        for(auto key:{L"admin1",L"country"}){
            std::wstring area(place.GetNamedString(key,L""));
            if(validText(area,60)&&area!=c.name&&area!=c.region){
                if(!c.region.empty())c.region+=L" · ";
                c.region+=area;
            }
        }
        out.push_back(std::move(c));
    }
    return out;
}
WeatherView parseWeather(std::wstring_view json){
    auto root=JsonObject::Parse(winrt::hstring(json));
    auto now=root.GetNamedObject(L"current"), daily=root.GetNamedObject(L"daily"), hourly=root.GetNamedObject(L"hourly");
    WeatherView v;
    std::wstring stamp(now.GetNamedString(L"time"));
    v.localMinute=minuteOfDay(stamp);
    v.temp=temp(now.GetNamedNumber(L"temperature_2m"));
    // Optional observations may be null or absent at individual stations.
    // Do not discard a valid forecast or invent a zero reading in that case.
    auto metric=[&](PCWSTR key,int low,int high)->std::optional<int>{
        if(!now.HasKey(key))return {};
        const auto value=now.GetNamedValue(key);
        if(value.ValueType()!=JsonValueType::Number)return {};
        const auto number=value.GetNumber();
        if(!std::isfinite(number)||number<low||number>high)return {};
        return int(std::round(number));
    };
    v.feelsLike=metric(L"apparent_temperature",-150,120);
    v.humidity=metric(L"relative_humidity_2m",0,100);
    v.windKph=metric(L"wind_speed_10m",0,600);
    v.day=daylight(now.GetNamedNumber(L"is_day"));
    v.code=code(now.GetNamedNumber(L"weather_code"));
    auto dates=daily.GetNamedArray(L"time");
    unsigned date=0;
    while(date<dates.Size() && dates.GetStringAt(date)!=stamp.substr(0,10))++date;
    require(date<dates.Size());
    v.sunrise=sunTime(daily,L"sunrise",date,stamp);
    v.sunset=sunTime(daily,L"sunset",date,stamp);
    // current.time can be rounded to a 15 minute weather observation. Anchor
    // the light to wall time if the offset agrees with that observation.
    const double offset=root.GetNamedNumber(L"utc_offset_seconds",86400.);
    v.sampledAt=GetTickCount64();
    if(std::abs(offset)<=14*3600){
        SYSTEMTIME utc{};GetSystemTime(&utc);
        int minute=(utc.wHour*60+utc.wMinute+int(offset/60)+1440)%1440;
        if(minute>=v.localMinute && minute-v.localMinute<30){
            v.localMinute=minute;
            v.sampledAt-=std::min(v.sampledAt,ULONGLONG(utc.wSecond)*1000+utc.wMilliseconds);
        }
    }
    v.high=temp(daily.GetNamedArray(L"temperature_2m_max").GetNumberAt(date));
    v.low=temp(daily.GetNamedArray(L"temperature_2m_min").GetNumberAt(date));
    require(v.low<=v.high);
    // All timestamps are local to the selected city. Compare ISO timestamps
    // directly so the PC's timezone never shifts midnight or the daily range.
    auto times=hourly.GetNamedArray(L"time"), temps=hourly.GetNamedArray(L"temperature_2m");
    auto codes=hourly.GetNamedArray(L"weather_code"), days=hourly.GetNamedArray(L"is_day");
    unsigned start=0;
    while(start<times.Size() && std::wstring_view(times.GetStringAt(start))<=stamp)++start;
    require(start+v.hours.size()<=std::min({times.Size(),temps.Size(),codes.Size(),days.Size()}));
    for(auto& h:v.hours){
        h={minuteOfDay(times.GetStringAt(start))/60,temp(temps.GetNumberAt(start)),
           code(codes.GetNumberAt(start)),daylight(days.GetNumberAt(start))};
        ++start;
    }
    v.valid=true;
    return v;
}

std::vector<City> search(const std::wstring& name){
    std::wstring city=name;
    std::replace(city.begin(),city.end(),L'，',L',');
    auto encoded=winrt::Windows::Foundation::Uri::EscapeComponent(city);
    return parseCities(get(L"geocoding-api.open-meteo.com",L"/v1/search?name="+
        std::wstring(encoded)+L"&count=6&language=zh&format=json"));
}
WeatherView fetch(double lat,double lon){
    require(std::abs(lat)<=90 && std::abs(lon)<=180);
    auto path=std::format(L"/v1/forecast?latitude={:.4f}&longitude={:.4f}",lat,lon);
    path+=L"&current=temperature_2m,weather_code,is_day,apparent_temperature,relative_humidity_2m,wind_speed_10m"
          L"&wind_speed_unit=kmh&daily=temperature_2m_max,temperature_2m_min,sunrise,sunset"
          L"&hourly=temperature_2m,weather_code,is_day&timezone=auto&forecast_days=2";
    return parseWeather(get(L"api.open-meteo.com",path));
}
} // namespace widgets::forecast

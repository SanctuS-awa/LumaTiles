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
    Http session(WinHttpOpen(L"LumaTiles/0.1.0",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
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
int hour(std::wstring_view t){
    require(t.size()==16 && t[10]==L'T' && t[13]==L':' &&
            t[11]>=L'0' && t[11]<=L'2' && t[12]>=L'0' && t[12]<=L'9');
    int h=(t[11]-L'0')*10+t[12]-L'0';
    require(h<24);
    return h;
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
    hour(stamp);
    v.temp=temp(now.GetNamedNumber(L"temperature_2m"));
    v.day=daylight(now.GetNamedNumber(L"is_day"));
    v.code=code(now.GetNamedNumber(L"weather_code"));
    auto dates=daily.GetNamedArray(L"time");
    unsigned date=0;
    while(date<dates.Size() && dates.GetStringAt(date)!=stamp.substr(0,10))++date;
    require(date<dates.Size());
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
        h={hour(times.GetStringAt(start)),temp(temps.GetNumberAt(start)),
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
    path+=L"&current=temperature_2m,weather_code,is_day&daily=temperature_2m_max,temperature_2m_min"
          L"&hourly=temperature_2m,weather_code,is_day&timezone=auto&forecast_days=2";
    return parseWeather(get(L"api.open-meteo.com",path));
}
} // namespace widgets::forecast

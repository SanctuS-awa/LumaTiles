// Private to WidgetArt.cpp. Coordinates use a 24-unit icon grid and never
// sample the background. All silhouettes share the card's device-independent
// geometry cache; the gradient brushes belong only to this foreground pass.
struct WeatherSymbols {
    Art& art;
    ID2D1DeviceContext* dc;
    D2D1::Matrix3x2F original;
    D2D1::Matrix3x2F symbol;
    ComPtr<ID2D1LinearGradientBrush> sunPaint,moonPaint,cloudPaint;
    enum Shape { Cloud, Crescent, Bolt };

    explicit WeatherSymbols(Art& context) : art(context),dc(art.dc) {
        dc->GetTransform(&original);
    }
    ~WeatherSymbols(){dc->SetTransform(original);}
    void local(float x,float y,float scale=1){
        auto transform=D2D1::Matrix3x2F::Scale(scale,scale)*
                       D2D1::Matrix3x2F::Translation(x-12*scale,y-12*scale)*symbol;
        dc->SetTransform(transform);
    }
    ID2D1PathGeometry* shape(Shape index){
        auto& cached=art.resources.weatherPaths[index];
        if(cached) return cached.Get();
        ComPtr<ID2D1PathGeometry> path;
        ComPtr<ID2D1GeometrySink> s;
        check(art.resources.factory->CreatePathGeometry(&path));
        check(path->Open(&s));
        auto curve=[&](float a,float b,float c,float d,float x,float y){
            s->AddBezier(D2D1::BezierSegment(Point2F(a,b),Point2F(c,d),Point2F(x,y)));
        };
        switch(index){
        case Cloud:
            s->BeginFigure(Point2F(6,18.7f),D2D1_FIGURE_BEGIN_FILLED);
            curve(-.3f,18.7f,-.55f,9.2f,5.9f,9.2f);
            curve(7.7f,2.6f,17.4f,3.4f,18.35f,10.2f);
            curve(24.6f,10.1f,24.4f,18.7f,18.4f,18.7f);
            break;
        case Crescent:
            s->BeginFigure(Point2F(12.1f,2.35f),D2D1_FIGURE_BEGIN_FILLED);
            curve(6.8f,2.1f,2,6.45f,2,12.1f);
            curve(2,17.55f,6.45f,22,11.95f,22);
            curve(16.8f,22,20.6f,18.72f,21.5f,14.6f);
            curve(21.63f,14.1f,21.13f,13.75f,20.7f,13.93f);
            curve(13.95f,16.6f,8.34f,9.6f,12.56f,3.25f);
            curve(12.8f,2.86f,12.57f,2.35f,12.1f,2.35f);
            break;
        case Bolt:
            s->BeginFigure(Point2F(12,12.6f),D2D1_FIGURE_BEGIN_FILLED);
            for(auto p:{Point2F(8.6f,18.45f),Point2F(11.8f,18.45f),
                        Point2F(10.5f,23.6f),Point2F(16,16.3f),
                        Point2F(12.75f,16.3f),Point2F(15.1f,12.6f)}) s->AddLine(p);
            break;
        }
        s->EndFigure(D2D1_FIGURE_END_CLOSED);
        check(s->Close());
        cached=std::move(path);
        return cached.Get();
    }
    ColorF tone(unsigned value) const {return art.v.contrast ? art.ink : ColorF(value);}
    ID2D1Brush* gradient(ComPtr<ID2D1LinearGradientBrush>& paint,ColorF top,ColorF bottom){
        if(art.v.contrast) return art.brush(art.ink);
        if(!paint){
            D2D1_GRADIENT_STOP stops[]={{0,top},{1,bottom}};
            ComPtr<ID2D1GradientStopCollection> colors;
            check(dc->CreateGradientStopCollection(stops,2,&colors));
            check(dc->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(Point2F(10,5),Point2F(13,19)),colors.Get(),&paint));
        }
        return paint.Get();
    }
    void silhouette(Shape kind,ID2D1Brush* fill=nullptr){
        auto* geometry=shape(kind);
        const auto edge=art.v.contrast ? art.opposite : ColorF(0x0a203a,art.v.light ? .41f : .32f);
        dc->DrawGeometry(geometry,art.brush(edge),kind==Bolt ? 1.25f : .98f);
        if(kind==Bolt) fill=art.brush(tone(0xffc532));
        else if(art.v.contrast) fill=art.brush(art.ink);
        dc->FillGeometry(geometry,fill);
    }
    void sun(){
        ColorF gold=tone(0xffbd1c);
        for(int i=0;i<8;i++){
            const float a=i*.7853981634f;
            auto ray=[&](float r){return Point2F(12+r*std::cos(a),12+r*std::sin(a));};
            if(!art.v.contrast) art.stroke(ray(8.6f),ray(10.7f),2.3f,ColorF(0x693300,.24f));
            art.stroke(ray(8.6f),ray(10.7f),1.78f,gold);
        }
        auto d=D2D1::Ellipse(Point2F(12,12),6.38f,6.38f);
        if(!art.v.contrast) dc->DrawEllipse(d,art.brush(ColorF(0x874000,.34f)),1.05f);
        dc->FillEllipse(d,gradient(sunPaint,ColorF(0xffe973),ColorF(0xff9900)));
    }
    void moon(){
        silhouette(Crescent,gradient(moonPaint,ColorF(0xffffff),ColorF(0xcde8ff)));
        auto sparkle=[&](float x,float y,float r){
            auto white=tone(0xfff3b7);
            art.stroke(Point2F(x,y-r),Point2F(x,y+r),1.08f,white);
            art.stroke(Point2F(x-r*.75f,y),Point2F(x+r*.75f,y),1.08f,white);
        };
        sparkle(17,6.5f,1.9f);
        art.disk(Point2F(21.2f,10.3f),.95f,tone(0xffffff));
    }
    void icon(int code,bool day,float x,float y,float size){
        const float s=size/24.f;
        symbol=D2D1::Matrix3x2F::Scale(s,s)*D2D1::Matrix3x2F::Translation(x-size*.5f,y-size*.5f)*original;
        const bool clear=code==0,partial=code==1 || code==2;
        const bool fog=code==45 || code==48, snow=(code>=71 && code<=77) || code==85 || code==86;
        const bool storm=code>=95;
        const bool rain=(code>=51 && code<=67) || (code>=80 && code<=82);
        if(clear || partial){
            if(clear) local(12,12);
            else local(8.3f,8.5f,code==1 ? .70f : .58f);
            if(day) sun(); else moon();
        }
        if(!clear){
            if(partial) local(14,15.3f,code==1 ? .76f : .9f);
            else if(rain || snow || storm || fog) local(12,9.1f,.96f);
            else local(12,12);
            silhouette(Cloud,gradient(cloudPaint,ColorF(0xffffff),ColorF(0xc2dbee)));
        }
        local(12,12);
        if(storm) silhouette(Bolt);
        if(fog){
            const auto mist=tone(art.v.light ? 0x405f75 : 0xdbeffa);
            art.stroke(Point2F(3.9f,18.3f),Point2F(17,18.3f),1.65f,mist);
            art.stroke(Point2F(8,21.4f),Point2F(20.1f,21.4f),1.65f,mist);
        }
        if(snow){
            const auto ice=tone(art.v.light ? 0x125992 : 0xe7faff);
            for(int n=0;n<3;++n){
                float cx=6.4f+n*5.6f,cy=n==1 ? 21.f : 18.85f;
                for(int axis=0;axis<3;++axis){
                    float dx=1.75f*std::sin(axis*1.0472f),dy=1.75f*std::cos(axis*1.0472f);
                    art.stroke(Point2F(cx-dx,cy-dy),Point2F(cx+dx,cy+dy),1.05f,ice);
                }
            }
        }
        if(rain || storm){
            auto water=tone(art.v.light ? 0x006dbd : 0x60ceff);
            for(int n=0;n<3;++n){
                if(storm && n==1) continue;
                float cx=6.8f+n*6.1f;
                float length=code<=57 ? 1.65f : n==1 ? 4.5f : 3.f;
                Point from=Point2F(cx,17.7f),to=Point2F(cx-length*.42f,17.7f+length);
                if(!art.v.contrast) art.stroke(from,to,2.55f,alpha(art.opposite,.3f));
                art.stroke(from,to,1.77f,water);
            }
        }
        dc->SetTransform(original);
    }
};

std::wstring_view condition(int code){
    switch(code){
    case 0: return L"晴";
    case 1: return L"晴间多云";
    case 2: return L"多云";
    case 3: return L"阴";
    case 45: case 48: return L"有雾";
    case 51: case 53: case 55: return L"毛毛雨";
    case 56: case 57: case 66: case 67: return L"冻雨";
    case 61: return L"小雨";
    case 63: return L"中雨";
    case 65: return L"大雨";
    case 71: return L"小雪";
    case 73: return L"中雪";
    case 75: return L"大雪";
    case 77: return L"雪粒";
    case 80: case 81: case 82: return L"阵雨";
    case 85: case 86: return L"阵雪";
    case 95: case 97: return L"雷雨";
    case 96: case 99: return L"雷雨冰雹";
    default: return L"天气";
    }
}

void Art::weather(){
    const auto& data=v.weather;
    WeatherSymbols icons(*this);
    constexpr float left=18.f;
    const float right=(v.wideCard?wide:side)-left;
    auto widthOf=[](IDWriteTextLayout* text){
        DWRITE_TEXT_METRICS metrics{};
        check(text->GetMetrics(&metrics));
        return metrics.width;
    };
    auto trailing=[&](std::wstring_view text,Font face,float size,float edge,float y,ColorF color){
        auto glyphs=resources.layout({face,size,true},text,right-left);
        const float x=edge-widthOf(glyphs.Get());
        drawText(glyphs.Get(),Point2F(x,y-40.f),size,color);
        return x;
    };
    const float detail=v.detail.value();
    auto city=[&](std::wstring_view name,float x,float y,float end){
        const float room=end-x-(data.valid?16.f:0.f);
        auto glyphs=resources.layout({Font::City,17.f,true},name,room);
        drawText(glyphs.Get(),Point2F(x,y-40.f),17,ink);
        if(!data.valid)return;
        const float cx=x+std::min(widthOf(glyphs.Get()),room)+10.f;
        const float dy=(1.f-2.f*detail)*1.9f;
        const auto hint=alpha(ink,v.contrast?1.f:.7f);
        stroke({cx-3.7f,y-dy},{cx,y+dy},1.55f,hint);
        stroke({cx,y+dy},{cx+3.7f,y-dy},1.55f,hint);
    };

    // Both sizes keep the city and current reading. Use the condition line
    // for transient status instead of reserving a permanent footer.
    if(!data.valid){
        const bool empty=data.city.empty()&&!data.loading&&data.error.empty();
        const auto name=data.city.empty()?L"天气":data.city;
        const auto status=data.loading?L"正在更新天气…":
                          data.error.empty()?L"右键可刷新天气":data.error;
        if(v.wideCard){
            icons.icon(1,true,53,84,62);
            city(name,102,69,right);
            label(empty?L"请在「桌面小组件」设置中选择城市":status,Font::Item,13,102,99,right-102,subtle,true);
        }else{
            city(name,left,27,right);
            icons.icon(1,true,84,83,63);
            label(empty?L"请在设置中选择城市":status,Font::Item,14,84,137,right-left,subtle);
        }
        return;
    }

    const float minute=data.cityMinute(GetTickCount64());
    const bool daylight=data.hasSunTimes() ? minute>=data.sunrise && minute<data.sunset : data.day;
    auto summary=[&](float x,float y,float room){
        if(!data.error.empty())
            label(data.error+L" · 上次预报",Font::Item,12,x,y,room,subtle,true);
        else if(data.loading)
            label(L"正在更新…",Font::Item,14,x,y,room,subtle,true);
        else
            label(condition(data.code),Font::Chinese,14,x,y,room,subtle,true);
    };
    const auto range=L"最高 "+std::to_wstring(data.high)+L"°  最低 "+std::to_wstring(data.low)+L"°";
    focus(WeatherDetail,RectF(6,6,right+12,162),22);
    const auto metric=[](std::optional<int> reading,PCWSTR unit)->std::wstring{
        return reading?std::to_wstring(*reading)+unit:L"—";
    };
    const auto time=[](int minutes){return pairDigits(minutes/60)+L":"+pairDigits(minutes%60);};
    constexpr PCWSTR names[]={L"体感",L"湿度",L"风速"};
    const auto readings=[&]{return std::array<std::wstring,3>{
        metric(data.feelsLike,L"°"),metric(data.humidity,L"%"),metric(data.windKph,L" km/h")};};
    const float normal=std::max(0.f,1.f-detail*1.65f);
    const float extra=std::max(0.f,1.f-(1.f-detail)*1.65f);
    if(!v.wideCard){
        // On the square, give the reading and symbol their own row. Even
        // subzero temperatures must leave a clear gutter before the icon.
        city(data.city,left,27,right);
        detailLayer(*this,normal,{84,40},1.f-.08f*detail,-11*detail,[&]{
            WeatherSymbols compact(*this);
            const auto reading=std::to_wstring(data.temp)+L"°";
            const auto run=resources.layout({Font::Numeral,47.f,true},reading,right-left);
            const float size=47.f*std::min(1.f,82.f/std::max(1.f,widthOf(run.Get())));
            label(reading,Font::Numeral,size,left-2,68,86,ink,true);
            compact.icon(data.code,daylight,128,69,data.code==3?48.f:43.f);
            summary(left,111,right-left);
            label(range,Font::Chinese,12.5f,left,138,right-left,subtle,true);
        });
        detailLayer(*this,extra,{84,40},.90f+.10f*detail,17*(1-detail),[&]{
            const auto values=readings();
            for(int i=0;i<3;++i){
                const float y=data.hasSunTimes()?57.f+26*i:62.f+32*i;
                label(names[i],Font::Chinese,13,left,y,48,subtle,true);
                trailing(values[i],Font::Time,16,right,y,ink);
            }
            if(data.hasSunTimes()){
                label(L"↑ "+time(data.sunrise),Font::Numeral,13,left,138,64,subtle,true);
                trailing(L"↓ "+time(data.sunset),Font::Numeral,13,right,138,subtle);
            }
        });
        return;
    }

    // Current conditions form a single line of sight: symbol, place, reading.
    // Measure the signed temperature first so long names cannot touch it.
    icons.icon(data.code,daylight,44,43,data.code==3?55.f:50.f);
    const float unit=trailing(L"°C",Font::Time,16,right,24,ink);
    const float number=trailing(std::to_wstring(data.temp),Font::Numeral,39,unit-2,30,ink);
    city(data.city,82,29,number-12);
    const float rangeStart=trailing(range,Font::Chinese,12.5f,right,57,subtle);
    summary(82,57,rangeStart-90);

    // The future hours are six equal columns, using the city's local day.
    // Use spacing instead of a rule through the glass to separate the groups.
    detailLayer(*this,normal,{175,76},1.f-.08f*detail,-12*detail,[&]{
        WeatherSymbols hourIcons(*this);
        const float pitch=(right-left)/6;
        int last=minute<0 ? -1 : int(minute/60);
        for(int i=0;i<6;++i){
            const auto& h=data.hours[i];
            const float x=left+(i+.5f)*pitch;
            const auto when=(h.hour<last?L"明日":L"")+std::to_wstring(h.hour)+L"时";
            label(when,Font::Chinese,11.5f,x,90,pitch,subtle);
            hourIcons.icon(h.code,h.day,x,115,24);
            label(std::to_wstring(h.temp)+L"°",Font::Time,15,x,141,pitch,ink);
            last=h.hour;
        }
    });
    detailLayer(*this,extra,{175,76},.93f+.07f*detail,18*(1-detail),[&]{
        const auto values=readings();
        const float pitch=(right-left-(data.hasSunTimes()?111.f:0.f))/3.f;
        for(int i=0;i<3;++i){
            const float x=left+(i+.5f)*pitch;
            label(names[i],Font::Chinese,12,x,96,pitch,subtle);
            label(values[i],Font::Time,i==2?14.f:20.f,x,127,pitch,ink);
        }
        if(!data.hasSunTimes())return;
        // Sun position is in the selected city's local clock, exactly like
        // the lighting pass. At night leave the trajectory unlit.
        auto solar=[&](float fraction){
            return Point2F(right-88+72*fraction,121-28*std::sin(3.14159265f*fraction));
        };
        const float position=(minute-data.sunrise)/(data.sunset-data.sunrise);
        const auto sun=v.contrast?ink:ColorF(v.light?0xbc5800:0xffcd56);
        for(int i=1;i<=32;++i){
            const auto col=daylight&&i<=32*position?sun:alpha(ink,.52f);
            dc->DrawLine(solar((i-1)/32.f),solar(i/32.f),brush(col),1.8f);
        }
        if(daylight)disk(solar(position),5.f,sun);
        for(int i=0;i<=1;++i){
            auto p=solar(float(i));
            disk(p,2.2f,ink);
            label(time(i?data.sunset:data.sunrise),Font::Time,12.5f,p.x,139,50,subtle);
        }
    });
}

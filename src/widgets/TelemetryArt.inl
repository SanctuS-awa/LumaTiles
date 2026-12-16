// Draw over the same refracted surface as the clock. The empty part of a
// ring remains visible even at zero and in monochrome high contrast mode.
void Art::gauge(Point p,float r,float width,float percent,ColorF tint){
    ring(p,r,width,alpha(ink,.24f));
    if(percent<=0)return;
    if(percent>=100){
        dc->DrawEllipse(D2D1::Ellipse(p,r,r),brush(tint),width);
        return;
    }
    const float angle=6.2831853f*percent*.01f;
    const Point start{p.x,p.y-r};
    const Point end{p.x+std::sin(angle)*r,p.y-std::cos(angle)*r};
    ComPtr<ID2D1PathGeometry> path;
    ComPtr<ID2D1GeometrySink> sink;
    check(resources.factory->CreatePathGeometry(&path));
    check(path->Open(&sink));
    sink->BeginFigure(start,D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment(end,D2D1::SizeF(r,r),0,D2D1_SWEEP_DIRECTION_CLOCKWISE,
                                  percent>50?D2D1_ARC_SIZE_LARGE:D2D1_ARC_SIZE_SMALL));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    check(sink->Close());
    dc->DrawGeometry(path.Get(),brush(tint),width);
    disk(start,width*.5f,tint);
    disk(end,width*.5f,tint);
}

std::wstring meterReading(int percent){
    return percent<0?L"—":std::to_wstring(percent)+L"%";
}

void Art::systemStatus(){
    const auto& stats=v.telemetry;
    const auto mint=v.contrast?ink:ColorF(v.light?0x00734b:0x75edba);
    const auto violet=v.contrast?ink:ColorF(v.light?0x6730ad:0xd9bcff);
    auto metric=[&](int index,std::wstring_view name,int LoadSample::*field,ColorF tint){
        const int value=stats.load().*field;
        const auto number=meterReading(value);
        if(!v.wideCard){
            const float y=28.f+46.f*index;
            label(name,Font::Title,15,18,y,68,ink,true);
            auto run=resources.layout({Font::Time,18.f,true},number,69);
            DWRITE_TEXT_METRICS m{};
            check(run->GetMetrics(&m));
            drawText(run.Get(),Point2F(side-18-m.width,y-40),18,ink);
            const float left=21,right=side-left;
            const auto track=RoundedRect(RectF(left-3,y+13,right+3,y+19),3,3);
            dc->FillRoundedRectangle(track,brush(alpha(opposite,.32f)));
            dc->FillRoundedRectangle(track,brush(alpha(ink,.25f)));
            if(value>0)stroke({left,y+16},{left+(right-left)*value*.01f,y+16},6,tint);
            return;
        }
        const float x=wide*.5f+109*(index-1);
        label(name,Font::Title,14,x,23,92,ink);
        gauge({x,77},33,6,float(value),tint);
        label(number,Font::Time,value==100?19.f:22.f,x,76,66,ink);
        // A fixed 0–100% scale lets the three histories be compared directly.
        // Skip holes rather than inventing a slope from zero on resume.
        constexpr float half=40,base=146,height=23;
        dc->DrawLine({x-half,base},{x+half,base},brush(alpha(ink,.31f)),1);
        const auto& history=stats.history;
        bool connected=false;
        Point prev{};
        for(size_t i=0;i<history.size();++i){
            const int sample=history[i].*field;
            if(sample<0){connected=false;continue;}
            const Point next{x-half+2*half*float(i)/float(history.size()-1),base-height*sample*.01f};
            if(connected){
                if(!v.contrast)dc->DrawLine(prev,next,brush(alpha(opposite,.28f)),3);
                stroke(prev,next,1.85f,tint);
            }
            prev=next;
            connected=true;
        }
        if(connected)disk(prev,2.3f,tint);
    };
    metric(0,L"CPU",&LoadSample::cpu,blue);
    metric(1,L"内存",&LoadSample::memory,mint);
    metric(2,L"GPU",&LoadSample::gpu,violet);
}

void Art::battery(){
    using Presence=PowerSample::Presence;
    using Source=PowerSample::Source;
    const auto& b=v.telemetry.battery;
    const bool mains=b.source==Source::Outlet;
    const bool missing=b.presence==Presence::Absent;
    const bool known=b.percent>=0;
    const bool full=mains&&b.percent==100;
    const auto green=v.contrast?ink:ColorF(v.light?0x007537:0x75f699);
    const auto tint=!known?subtle:b.charging||full?green:b.saver?orange:b.percent<=20?red:green;
    const auto& accessories=v.telemetry.accessories;
    const bool connected=!accessories.empty();
    const Point center=v.wideCard?Point{83,84}:Point{side*.5f,connected?56.f:64.f};
    std::wstring_view state,detail;
    std::wstring estimate;
    if(missing||b.presence==Presence::Unknown){
        state=missing?L"未检测到电池":L"电源信息不可用";
        if(mains)detail=L"已接通电源";
    }else{
        if(full)state=L"已充满";
        else if(b.charging)state=L"正在充电";
        else if(mains)state=L"已接通电源";
        else if(b.source==Source::Battery)state=b.saver?L"节能模式":L"电池供电";
        else state=L"电池电量";
        if(!known)detail=L"电量未知";
        else if(b.remainingMinutes>0){
            const int h=b.remainingMinutes/60,m=b.remainingMinutes%60;
            estimate=L"预计剩余 ";
            if(h)estimate+=std::to_wstring(h)+L" 小时";
            if(h&&m)estimate+=L" ";
            if(m)estimate+=std::to_wstring(m)+L" 分钟";
            detail=estimate;
        }else if(v.wideCard&&b.saver&&b.source==Source::Battery)detail=L"电池供电";
        else if(v.wideCard&&mains&&!full&&!b.charging)detail=L"未在充电";
        else if(v.wideCard&&b.charging&&mains)detail=L"已接通电源";
    }
    gauge(center,v.wideCard?54.f:41.f,v.wideCard?9.f:7.f,float(b.percent),tint);
    if(known){
        const float size=v.wideCard?32.f:24.f;
        label(meterReading(b.percent),Font::Time,size,center.x,center.y-(b.charging?8.f:0.f),
              v.wideCard?100.f:76.f,ink);
    }
    if(b.charging){
        const float x=center.x,y=center.y+(known?(v.wideCard?20.f:16.f):0.f);
        const float s=known?(v.wideCard?1.25f:.95f):1.65f;
        ComPtr<ID2D1PathGeometry> bolt;
        ComPtr<ID2D1GeometrySink> sink;
        check(resources.factory->CreatePathGeometry(&bolt));
        check(bolt->Open(&sink));
        sink->BeginFigure({x+3*s,y-9*s},D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine({x-6*s,y+1*s});
        sink->AddLine({x,y+1*s});
        sink->AddLine({x-3*s,y+9*s});
        sink->AddLine({x+6*s,y-1*s});
        sink->AddLine({x,y-1*s});
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        check(sink->Close());
        dc->FillGeometry(bolt.Get(),brush(ink));
        dc->DrawGeometry(bolt.Get(),brush(ink),.65f);
    }else if(!known&&mains){
        const auto [x,y]=center;
        stroke({x-6,y-15},{x-6,y-5},3,ink);
        stroke({x+6,y-15},{x+6,y-5},3,ink);
        stroke({x,y+4},{x,y+15},3,ink);
        dc->FillRoundedRectangle(RoundedRect(RectF(x-10,y-6,x+10,y+9),7,7),brush(ink));
        dc->FillRoundedRectangle(RoundedRect(RectF(x-10,y-7,x+10,y),2,2),brush(ink));
    }else if(!known)label(L"—",Font::Time,30,center.x,center.y,65,subtle);
    if(connected){
        const int count=std::min(int(accessories.size()),v.wideCard?3:1);
        const float x=v.wideCard?158.f:15.f,right=v.wideCard?333.f:153.f;
        const float y0=v.wideCard?84.f-16.f*(count-1):137.f;
        if(!v.wideCard)label(state,Font::City,12,84,110,141,subtle);
        else label(state,Font::City,16,x,y0-28,right-x,ink,true);
        for(int i=0;i<count;++i){
            const auto& item=accessories[i];
            const float y=y0+32*i;
            gauge({x+8,y},7,2.4f,float(item.percent),item.percent<=20?red:green);
            label(item.name,Font::Item,12,x+22,y,right-x-61,ink,true);
            label(meterReading(item.percent),Font::Time,12,right-17,y,37,ink);
        }
    }else if(v.wideCard){
        label(L"电池",Font::Title,15,163,detail.empty()?62.f:45.f,160,subtle,true);
        label(state,Font::Title,22,162,detail.empty()?96.f:80.f,170,ink,true);
        label(detail,Font::Item,13,163,115,174,subtle,true);
    }else{
        label(state,Font::Title,16,center.x,detail.empty()?133.f:124.f,146,ink);
        label(detail,Font::Item,11.5f,center.x,145,148,subtle);
    }
}

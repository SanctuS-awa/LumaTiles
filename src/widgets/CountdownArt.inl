// The dial and the duration picker never share targets. In particular a
// pointer over a running countdown can only pause/resume or cancel it.
int timerHit(const View& v,float x,float y){
    if(v.timerDraft>=0){
        if(y>=118&&y<158&&x>=12&&x<156)
            return x<84?TimerReset:(v.timerDraft?TimerToggle:None);
        if(y>=27&&y<116&&(y<54||y>=87)&&x>=12&&x<156){
            const int column=int((x-12)/48);
            return (y<71?TimerHourUp:TimerHourDown)+column;
        }
        return None;
    }
    if(!v.timer.active()&&inside({20,42,148,90},x,y))return TimerReset;
    for(int id:{TimerReset,TimerToggle}){
        const float dx=x-(id==TimerReset?59.f:109.f),dy=y-113.f;
        if(dx*dx+dy*dy<=21*21)return id;
    }
    return None;
}

void Art::countdown(){
    const float p=v.detail.value();
    constexpr Point anchor{84,67};
    // The picker unfolds around the time itself. The running face keeps
    // its ring and both controls fixed, including after a quick reversal.
    detailLayer(*this,std::max(0.f,1.f-p*1.55f),anchor,1.f-.14f*p,0,[&]{countdownFace(false);});
    detailLayer(*this,std::max(0.f,1.f-(1.f-p)*1.55f),anchor,.52f+.48f*p,0,[&]{countdownFace(true);});
}

void Art::countdownFace(bool picker){
    const auto& face=v.timer;
    const bool running=face.phase==TimerPhase::Running;
    const bool done=face.phase==TimerPhase::Done;
    const auto orangeInk=v.contrast?ink:ColorF(v.light?0xca5700:0xff9f0a);
    const auto dark=v.contrast?opposite:ColorF(0x241500);
    const auto accent=v.contrast?ink:ColorF(0xff9f0a);
    auto symbol=[&](int id,float x,float y,bool primary){
        const float radius=v.pressed==id?15.8f:v.hovered==id?18.5f:17.5f;
        auto circle=D2D1::Ellipse({x,y},radius,radius);
        disk({x,y},radius,primary?accent:alpha(ink,v.contrast?1.f:v.light?.14f:.21f));
        if(!v.contrast&&!primary)dc->DrawEllipse(circle,brush(alpha(ink,.22f)),.65f);
        if(v.pressed==id)disk({x,y},radius,alpha(opposite,.20f));
        focus(id,RectF(x-19,y-19,x+19,y+19),19);
        return primary?dark:v.contrast?opposite:ink;
    };
    if(picker){
        const int total=v.timerDraft>=0?v.timerDraft:v.lastDraft;
        constexpr PCWSTR units[]={L"时",L"分",L"秒"};
        constexpr int unitsInSeconds[]={3600,60,1};
        const auto band=RoundedRect(RectF(11,54,157,87),9,9);
        dc->FillRoundedRectangle(band,brush(alpha(ink,.14f)));
        for(int col=0;col<3;++col){
            const float x=36.f+48.f*col;
            label(units[col],Font::Chinese,11,x,17,42,subtle);
            for(int offset=-1;offset<=1;++offset){
                const int index=Countdown::roll(total,col,-offset)/unitsInSeconds[col]%(col?60:24);
                const int action=(offset<0?TimerHourUp:TimerHourDown)+col;
                auto color=offset==0?ink:v.hovered==action?orangeInk:alpha(ink,v.contrast?.92f:.50f);
                label(pairDigits(index),Font::Time,offset==0?25.f:16.f,x,69+offset*30.f,42,color);
                if(offset)focus(action,RectF(x-20,57+offset*30.f,x+20,83+offset*30.f),8);
            }
        }
        for(float x:{60.f,108.f}){
            disk({x,67},1.35f,subtle);disk({x,75},1.35f,subtle);
        }
        for(int id:{TimerReset,TimerToggle}){
            const bool save=id==TimerToggle;
            const float x=save?119.f:49.f;
            const Box b=RectF(x-32,120,x+32,151);
            const bool canSave=save&&total;
            dc->FillRoundedRectangle(RoundedRect(b,15.5f,15.5f),brush(canSave?accent:alpha(ink,.17f)));
            if(v.pressed==id)dc->FillRoundedRectangle(RoundedRect(b,15.5f,15.5f),brush(alpha(opposite,.15f)));
            label(save?L"确定":L"取消",Font::Title,13,x,135,60,canSave?dark:save?alpha(ink,.45f):ink,false,canSave);
            focus(id,b,15);
        }
        return;
    }

    // Keep the physical ring stationary. Only its swept angle changes.
    const Point center{84,84};
    gauge(center,68.5f,5.5f,100.f*face.seconds/face.duration,orangeInk);
    const int remaining=face.seconds;
    const bool hours=remaining>=3600;
    auto value=pairDigits((remaining/60)%60)+L":"+pairDigits(remaining%60);
    if(hours)value=pairDigits(remaining/3600)+L":"+value;
    label(value,Font::Numeral,hours?28.5f:43.f,84,66,135,done?orangeInk:ink);
    const auto left=symbol(TimerReset,59,113,false);
    const auto right=symbol(TimerToggle,109,113,true);
    if(face.active()||done){
        stroke({54.2f,108.2f},{63.8f,117.8f},2.25f,left);
        stroke({54.2f,117.8f},{63.8f,108.2f},2.25f,left);
    }else{
        // Pencil, with a separate nib and cap. The digits open the same picker.
        thread_local ComPtr<ID2D1PathGeometry> pencil;
        if(!pencil){
            ComPtr<ID2D1PathGeometry> path;
            ComPtr<ID2D1GeometrySink> sink;
            check(resources.factory->CreatePathGeometry(&path));
            check(path->Open(&sink));
            sink->BeginFigure({51,121},D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine({52.3f,116.1f});sink->AddLine({61,107.4f});
            sink->AddLine({64.6f,111});sink->AddLine({55.9f,119.7f});
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->BeginFigure({62.2f,106.2f},D2D1_FIGURE_BEGIN_FILLED);
            sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment({64.1f,103.8f},{66.3f,105.7f}));
            sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment({68.2f,107.9f},{65.8f,109.8f}));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            check(sink->Close());
            pencil=path;
        }
        dc->FillGeometry(pencil.Get(),brush(left));
    }
    if(running){
        for(float x:{105.3f,112.7f})
            dc->FillRoundedRectangle(RoundedRect(RectF(x-2,106,x+2,120),1.4f,1.4f),brush(right));
    }else{
        // Solid, optically centered play glyph with rounded vertices.
        thread_local ComPtr<ID2D1PathGeometry> play;
        if(!play){
            ComPtr<ID2D1PathGeometry> path;
            ComPtr<ID2D1GeometrySink> sink;
            check(resources.factory->CreatePathGeometry(&path));
            check(path->Open(&sink));
            sink->BeginFigure({104,107.3f},D2D1_FIGURE_BEGIN_FILLED);
            sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment({104,104.9f},{106.1f,106.1f}));
            sink->AddLine({116.1f,111.7f});
            sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment({118.5f,113},{116.1f,114.3f}));
            sink->AddLine({106.1f,119.9f});
            sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment({104,121.1f},{104,118.7f}));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            check(sink->Close());
            play=path;
        }
        dc->FillGeometry(play.Get(),brush(right));
    }
}

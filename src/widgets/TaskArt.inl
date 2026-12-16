// The marker, its animation and pointer interaction share one row centre.
float easeTask(float t){
    const float p=std::clamp(t,0.f,1.f);
    return p*p*(3-2*p);
}

Point checkPoint(Point center,float t,float scale=1.f){
    // Allocate particles by distance along the two strokes, including the elbow.
    const float u=std::clamp(t/.34f,0.f,1.f),v=std::clamp((t-.34f)/.66f,0.f,1.f);
    return Point2F(center.x+scale*(-5.f+3.6f*u+6.7f*v),
                   center.y+scale*(-.1f+3.6f*u-7.6f*v));
}

void taskMark(Art& a,Point center,ColorF color,float weight,float opacity,float scale=1.f){
    if(opacity<=0)return;
    const auto start=checkPoint(center,0,scale),elbow=checkPoint(center,.34f,scale),end=checkPoint(center,1,scale);
    auto stroke=[&](float w,ColorF ink){
        a.stroke(start,elbow,w,ink);
        a.stroke(elbow,end,w,ink);
    };
    if(!a.v.contrast)stroke(weight+1.3f,alpha(a.opposite,.28f*opacity));
    stroke(weight,alpha(color,opacity));
}

void taskBullet(Art& a,int id,bool done,Point center,ColorF tint){
    const auto& effects=a.v.effects;
    const auto it=std::find_if(effects.begin(),effects.end(),[&](const auto& e){return e.id==id;});
    const float time=it==effects.end()?1.f:it->progress;
    const float formed=done?easeTask((time-.64f)/.21f):1-easeTask(time/.15f);
    const bool pressed=a.v.pressed==id;
    const float pulse=done&&time>.64f?std::sin((time-.64f)*8.72665f):0.f;
    const float radius=(pressed?7.f:8.25f)+pulse*1.2f;
    const float ringOpacity=done?.34f+.56f*(1.f-easeTask(time/.25f)):.45f+.45f*easeTask(time/.65f);
    if(formed>0)a.disk(center,radius+.65f,alpha(tint,.16f*formed));
    a.ring(center,radius,1.42f,alpha(done?tint:a.ink,a.v.contrast?1.f:ringOpacity));
    if(pressed&&!done)a.disk(center,4,alpha(tint,.32f));

    if(time<1.f){
        // Particles launch from the rim in staggered groups and curve towards
        // exact samples of the check. Undo starts on those same strokes.
        constexpr int n=32;
        for(int i=0;i<n;++i){
            const float f=float(i)/(n-1);
            const float seed=float((i*17+id*7)%31)/31;
            const float delay=.12f*seed;
            const float t=std::clamp((time-delay)/(done?.68f:.85f),0.f,1.f);
            const float angle=2.399963f*i+.82f*id;
            const auto target=checkPoint(center,f);
            const float spread=12.f+9.f*seed;
            float x,yOffset,opacity;
            if(done){
                // Brief outward overshoot followed by a tangential pull.
                const float expand=easeTask(t/.31f);
                const float gather=easeTask((t-.24f)/.76f);
                const float theta=angle+.92f*t;
                const float reach=8.25f+(spread-8.25f)*expand;
                x=std::lerp(center.x+std::cos(theta)*reach,target.x,gather);
                yOffset=std::lerp(center.y+std::sin(theta)*reach,target.y,gather);
                opacity=easeTask(t/.15f)*(1-easeTask((time-.71f)/.16f));
            }else{
                const float drift=1.f-(1.f-t)*(1.f-t);
                x=target.x+std::cos(angle)*spread*drift;
                yOffset=target.y+(std::sin(angle)*spread-4.f)*drift+11.f*t*t;
                opacity=(1.f-easeTask((t-.24f)/.76f))*easeTask(time/.07f);
            }
            if(opacity<=0)continue;
            const auto pt=Point2F(x,yOffset);
            const float size=(.7f+.64f*seed)*(.58f+.42f*opacity);
            if(!a.v.contrast){
                a.disk(pt,size+1.2f,alpha(a.opposite,.14f*opacity));
                a.disk(pt,size+1.f,alpha(tint,.22f*opacity));
            }
            a.disk(pt,size,alpha(tint,opacity));
        }
    }
    taskMark(a,center,tint,2.25f,formed,1+.15f*pulse);
}

void taskInput(Art& a,ColorF tint,const TaskLayout& layout){
    const auto& entry=a.v.entry;
    const float x=layout.textLeft,y=layout.inputY,width=layout.inputWidth();
    a.ring(Point2F(layout.bullet,y),8.2f,1.45f,a.subtle);
    const auto field=RoundedRect(RectF(x-5,y-15,x+width+6,y+15),12,12);
    if(!a.v.contrast)a.dc->FillRoundedRectangle(field,a.brush(alpha(a.opposite,.14f)));
    a.dc->DrawRoundedRectangle(field,a.brush(alpha(a.ink,a.v.contrast?1.f:.22f)),.9f);
    if(!entry.active)return;
    if(entry.text.empty())a.label(L"输入待办事项",Font::Item,layout.font,x+3,y,width-3,alpha(a.ink,.68f),true);
    // The native Edit supplies UTF-16 selection endpoints. Shape once for
    // both selection and text so emoji and combining marks stay together.
    auto text=a.resources.layout({Font::Item,layout.font,true},entry.text,4096);
    auto at=[&](int index){
        DWRITE_HIT_TEST_METRICS metrics{};
        float left{},top{};
        if(index>0)check(text->HitTestTextPosition(UINT(index-1),TRUE,&left,&top,&metrics));
        return left;
    };
    const float cursor=at(entry.cursor);
    const float shift=std::max({0.f,at(entry.scroll),cursor-width+2.f});
    const float origin=x-shift;
    a.dc->PushAxisAlignedClip(RectF(x-1,y-13,x+width+1,y+13),D2D1_ANTIALIAS_MODE_ALIASED);
    if(entry.first!=entry.last)
        a.dc->FillRectangle(RectF(origin+at(entry.first),y-11,origin+at(entry.last),y+11),a.brush(alpha(a.blue,.41f)));
    a.drawText(text.Get(),Point2F(origin,y-40.f),layout.font,a.ink);
    if(entry.first==entry.last&&entry.caret)
        a.stroke(Point2F(origin+cursor,y-8),Point2F(origin+cursor,y+8),1.45f,tint);
    a.dc->PopAxisAlignedClip();
}

void Art::tasks(const State& state){
    const int count=int(state.tasks.size());
    const TaskLayout layout(v.wideCard);
    constexpr int rows=TaskLayout::rows;
    const float left=layout.textLeft,right=layout.textRight;
    const auto tint=state.taskTint&&!v.contrast?ColorF(taskTintRgb(state.taskTint,v.light)):ink;
    label(L"提醒事项",Font::Title,v.wideCard?16.5f:16.f,v.wideCard?19.f:16.f,24,layout.cancelX-24,ink,true);
    const float detail=v.detail.value();
    const auto plus=Point2F(layout.addX,25);
    detailLayer(*this,detail,plus,.15f+.85f*detail,0,[&]{
        const auto cancel=v.pressed==TaskCancel?ink:subtle;
        stroke(Point2F(layout.cancelX-5,20),Point2F(layout.cancelX+5,30),1.8f,cancel);
        stroke(Point2F(layout.cancelX-5,30),Point2F(layout.cancelX+5,20),1.8f,cancel);
        taskInput(*this,tint,layout);
    });
    taskMark(*this,plus,tint,2.35f,detail*(v.entry.valid?1.f:.35f),1.f+.45f*detail);
    if(detail<1){
        // An unfilled plus lets the card's own glass show through.
        const float r=(v.pressed==Add?5.8f:7.3f)*(1.f-detail*.55f);
        for(int pass=v.contrast?1:0;pass<2;++pass){
            const auto color=alpha(pass?tint:alpha(opposite,.26f),1-detail);
            const float w=pass?2.25f:3.45f;
            const float x=r*std::cos(detail*.7854f),y=r*std::sin(detail*.7854f);
            stroke(Point2F(plus.x-x,plus.y-y),Point2F(plus.x+x,plus.y+y),w,color);
            stroke(Point2F(plus.x+y,plus.y-x),Point2F(plus.x-y,plus.y+x),w,color);
        }
        focus(Add,RectF(plus.x-15,10,plus.x+15,40),15);
        if(!count){
            detailLayer(*this,std::max(0.f,1-2*detail),plus,1,8*detail,[&]{
                ring(Point2F(layout.bullet,layout.inputY),8.2f,1.45f,subtle);
                label(L"添加第一条待办",Font::Item,layout.font,left,layout.inputY,layout.textWidth(),subtle,true);
            });
            return;
        }
    }
    const int first=std::clamp(v.firstTask,0,std::max(0,count-rows));
    const int capacity=detail>=1.f?2:rows;
    for(int i=0;i<capacity&&first+i<count;++i){
        int id=first+i;
        if(v.entry.task>=first&&id>=v.entry.task)++id;
        if(id>=count)break;
        const auto& task=state.tasks[id];
        const Box b=layout.row(i,count);
        const float y=(b.top+b.bottom)/2;
        const float target=layout.inputY+(i+1)*36;
        const float shift=detail*(i<2?target-y:9);
        detailLayer(*this,i<2?1.f:std::max(0.f,1.f-2.f*detail),plus,1.f,shift,[&]{
            if(i>0)dc->DrawLine(Point2F(left,b.top),Point2F(right,b.top),brush(alpha(ink,.13f)),.7f);
            focus(id,b);
            taskBullet(*this,id,task.done,Point2F(layout.bullet,y),tint);
            auto glyphs=resources.layout({Font::Item,layout.font,true},task.text,layout.textWidth());
            drawText(glyphs.Get(),Point2F(left,y-40),layout.font,task.done&&!v.contrast?alpha(ink,.68f):ink);
            if(task.done&&!v.contrast){
                DWRITE_TEXT_METRICS m{};
                check(glyphs->GetMetrics(&m));
                float amount=1;
                for(auto& e:v.effects)if(e.id==id)amount=easeTask((e.progress-.48f)/.46f);
                if(amount>0)dc->DrawLine(Point2F(left,y+.5f),Point2F(left+std::min(m.width,layout.textWidth())*amount,y+.5f),
                                        brush(alpha(ink,.55f)),1.1f);
            }
        });
    }
    if(count>rows&&!v.entry.active&&(v.hover>0||v.focus>=0)){
        constexpr float track=101;
        const float h=std::max(12.f,track*float(rows)/count);
        const float y=49+(track-h)*first/(count-rows);
        const float x=layout.width-10;
        dc->FillRoundedRectangle(RoundedRect(RectF(x,y,x+2.5f,y+h),1.25f,1.25f),brush(alpha(ink,.58f)));
    }
}

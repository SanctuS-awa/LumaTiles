// The grid is shared by the renderer and hover hit testing. A marked date is
// information, not a button: its negative value never runs a click command.
struct CalendarGrid {
    std::chrono::year_month current,shown;
    int lead,lastDay,weeks;
    float step,first;
    explicit CalendarGrid(const View& v){
        using namespace std::chrono;
        current=year{v.now.wYear}/month{unsigned(v.now.wMonth)};
        shown=current+months{v.monthDelta};
        if(!current.ok()||!shown.ok()){lastDay=0;return;}
        lead=int(weekday{sys_days{shown/1}}.iso_encoding())-1;
        lastDay=int(unsigned((shown/last).day()));
        weeks=(lead+lastDay+6)/7;
        step=weeks==6?16.65f:weeks==5?20.f:24.f;
        first=103.f-(weeks-1)*step*.5f;
    }
    static float column(int i){return 84.f+(i-3)*20.3f;}
    float row(int i) const {return first+i*step;}
    bool includes(const SpecialDate& date) const {
        return date.year==int(shown.year())&&date.month==int(unsigned(shown.month()));
    }
    int markerAt(const State& state,float x,float y) const {
        if(!lastDay||x<13||x>155||y<first-step*.5f||y>=first+(weeks-.5f)*step)return None;
        const int day=int(std::round((y-first)/step))*7+int(std::round((x-column(0))/20.3f))-lead+1;
        for(const auto& date:state.dates)
            if(date.day==day&&includes(date))return None-day;
        return None;
    }
};

void Art::calendar(const State& state){
    using namespace std::chrono;
    const CalendarGrid grid(v);
    if(!grid.lastDay)return;
    const auto shown=grid.shown;
    const int yr=int(shown.year()),m=int(unsigned(shown.month()));
    const auto localDay=sys_days{grid.current/unsigned(v.now.wDay)};
    const int hovered=v.hovered<None ? None-v.hovered : 0;
    const wchar_t* monthsCN[]={L"一月",L"二月",L"三月",L"四月",L"五月",L"六月",
                              L"七月",L"八月",L"九月",L"十月",L"十一月",L"十二月"};
    const auto asDay=[](const SpecialDate& date){
        return sys_days{year{date.year}/unsigned(date.month)/unsigned(date.day)};
    };
    std::array<unsigned,32> marks{};
    std::array<const SpecialDate*,maxDates> matches{};
    int count=0;
    const SpecialDate* next=nullptr;
    for(const auto& date:state.dates){
        if(grid.includes(date)){
            ++marks[date.day];
            if(!hovered||date.day==hovered)matches[count++]=&date;
        }else if(v.wideCard&&asDay(date)>sys_days{shown/last}&&(!next||asDay(date)<asDay(*next))){
            next=&date;
        }
    }

    auto arrow=[&](int id,Box area,float x,float direction){
        const bool hot=v.hovered==id || v.focus==id || v.pressed==id;
        float visibility=hot ? 1.f : std::clamp(v.hover,0.f,1.f);
        if(visibility<=0) return;
        Point mid=Point2F(x+2*direction,22);
        disk(Point2F(x,22),11,alpha(opposite,visibility*(v.pressed==id ? .40f : hot ? .29f : .13f)));
        auto col=alpha(ink,visibility);
        stroke(Point2F(x-2*direction,17.7f),mid,1.8f,col);
        stroke(mid,Point2F(x-2*direction,26.3f),1.8f,col);
        focus(id,area);
    };
    if(hovered&&count&&!v.wideCard&&v.focus==None){
        // Temporarily borrow the header instead of covering the month grid.
        const bool multiple=count>1;
        label(matches[0]->title,Font::City,14,16,22,multiple?111.f:137.f,ink,true);
        if(multiple)label(L"另"+std::to_wstring(count-1),Font::Chinese,11,140,22,32,blue);
    }else{
        highlight(Today,monthLabel);
        label(monthsCN[m-1],Font::Title,15,16,21.5f,49,red,true);
        if(shown.year()!=grid.current.year())
            label(std::to_wstring(yr),Font::Numeral,11.5f,79,22,37,subtle);
        arrow(Previous,prevButton,113,-1);
        arrow(Next,nextButton,143,1);
    }

    constexpr std::wstring_view daysCN=L"一二三四五六日";
    for(int i=0;i<7;++i)
        label(daysCN.substr(i,1),Font::Chinese,10.5f,grid.column(i),43,20,subtle);

    for(int d=1;d<=grid.lastDay;++d){
        int index=grid.lead+d-1;
        const int col=index%7;
        float x=grid.column(col),y=grid.row(index/7);
        ColorF dateInk=col>=5 ? subtle : ink;
        const bool today=shown==grid.current && d==v.now.wDay;
        const float radius=grid.weeks==6?8.45f:9.55f;
        if(today){
            disk(Point2F(x,y),radius,v.contrast?ink:ColorF(0xdf2736));
            dateInk=v.contrast ? opposite : ColorF(ColorF::White);
        }else if(marks[d]){
            dateInk=blue;
            if(d==hovered)disk(Point2F(x,y),radius,alpha(blue,.21f));
        }
        label(std::to_wstring(d),Font::Numeral,grid.weeks==6?12.f:13.f,x,y-(marks[d]?1.1f:.4f),20,dateInk,false,today);
        if(marks[d]){
            const auto point=Point2F(x,y+(grid.weeks==6?6.1f:7.f));
            if(!today&&!v.contrast)disk(point,2.2f,alpha(opposite,.5f));
            disk(point,1.55f,today?dateInk:blue);
        }
    }
    if(!v.wideCard)return;
    // The second column belongs to the month in view. Hovering a marked day
    // narrows it to that day, including dates outside the three-row overview.
    constexpr float left=184,right=332,room=right-left;
    stroke(Point2F(168,19),Point2F(168,149),.7f,alpha(ink,.19f));
    auto weekdayCN=[&](sys_days day){
        return L"星期"+std::wstring(daysCN.substr(weekday{day}.iso_encoding()-1,1));
    };
    if(count>1){
        int start=0;
        if(shown==grid.current)
            while(start+3<count&&matches[start]->day<v.now.wDay)++start;
        label(L"特殊日期",Font::Title,14,left,22,room,ink,true);
        if(count>3)label(L"共 "+std::to_wstring(count)+L" 项",Font::Chinese,11,305,22,58,subtle);
        const float step=count==2?52.f:39.f;
        for(int i=0;i<3&&start+i<count;++i){
            const auto& date=*matches[start+i];
            const auto day=asDay(date);
            const float y=(count==2?68.f:56.f)+step*i;
            const auto color=day==localDay?red:blue;
            stroke(Point2F(left+1,y-12),Point2F(left+1,y+12),2.8f,color);
            auto when=std::to_wstring(date.day)+L" 日  "+weekdayCN(day);
            label(when,Font::Chinese,11.f,left+10,y-8.5f,room-10,subtle,true);
            label(date.title,Font::City,14.f,left+10,y+8.f,room-10,ink,true);
        }
        return;
    }
    const bool current=shown==grid.current;
    const SpecialDate* event=count?matches[0]:current?next:nullptr;
    const auto day=event?asDay(*event):current?localDay:sys_days{shown/1};
    const bool today=day==localDay;
    const auto month=std::to_wstring(int(year_month_day{day}.year()))+L" 年 "+
                     std::to_wstring(unsigned(year_month_day{day}.month()))+L" 月";
    const auto number=event?event->day:current?int(v.now.wDay):m;
    label(event?(count?L"特殊日期":L"下个特殊日期"):current?L"今天":L"月历",
          Font::Title,14,left,22,room,today?red:blue,true);
    label(std::to_wstring(number),Font::Time,43,left,62,55,ink,true);
    const float detail=left+(number<10?32.f:57.f);
    label((event||current)?weekdayCN(day):L"月",Font::Chinese,14,detail,71,right-detail,subtle,true);
    label(event?event->title:month,Font::City,16,left,106,room,ink,true);
    const auto delta=(day-localDay).count();
    const auto detailText=event
        ?(today?std::wstring(L"今天"):!count?month:delta>0?L"还有 "+std::to_wstring(delta)+L" 天":
            std::to_wstring(-delta)+L" 天前")
        :current?L"本月还剩 "+std::to_wstring(grid.lastDay-v.now.wDay)+L" 天":
            L"本月共 "+std::to_wstring(grid.lastDay)+L" 天";
    label(detailText,Font::Item,12.5f,left,135,room,subtle,true);
}

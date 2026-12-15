// Part of SettingsWindow.cpp. The calendar has its own collection and never
// uses a reminder id, completion state or notification.
namespace {
std::chrono::year_month monthOf(const SYSTEMTIME& t){
    return std::chrono::year{t.wYear}/unsigned(t.wMonth);
}
int monthStart(const SYSTEMTIME& t){
    return int(std::chrono::weekday{std::chrono::sys_days{monthOf(t)/1}}.iso_encoding())-1;
}
int daysInMonth(const SYSTEMTIME& t){
    return int(unsigned((monthOf(t)/std::chrono::last).day()));
}
int dateKey(const widgets::SpecialDate& d){
    return (d.year*100+d.month)*100+d.day;
}
}

std::wstring SettingsWindow::dateName()const{
    wchar_t text[widgets::maxDateTitle+1]{};
    GetWindowTextW(dateTitle,text,int(std::size(text)));
    std::wstring value(text);
    for(wchar_t& c:value)if(c<32||c==0x2028||c==0x2029)c=L' ';
    auto visible=[](wchar_t c){return c!=0x3000&&c!=0xa0&&!std::iswspace(c);};
    auto start=std::find_if(value.begin(),value.end(),visible);
    if(start==value.end())return {};
    std::wstring name(start,std::find_if(value.rbegin(),value.rend(),visible).base());
    if(!WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,name.data(),int(name.size()),
                            nullptr,0,nullptr,nullptr))return {};
    return name;
}

void SettingsWindow::resetDateEditor(){
    editingDate=-1;
    confirmDelete=false;
    GetLocalTime(&selectedDay);
    SetWindowTextW(dateTitle,L"");
    SendMessageW(dateList,LB_RESETCONTENT,0,0);
    for(const auto& d:app.desk.state.dates){
        const auto title=std::to_wstring(d.year)+L"年"+std::to_wstring(d.month)+
            L"月"+std::to_wstring(d.day)+L"日  "+d.title;
        SendMessageW(dateList,LB_ADDSTRING,0,LPARAM(title.c_str()));
    }
    if(ready)sync();
}

void SettingsWindow::changeMonth(int delta){
    using namespace std::chrono;
    const auto next=monthOf(selectedDay)+months{delta};
    if(!widgets::validDate(int(next.year()),int(unsigned(next.month())),1))return;
    selectedDay.wYear=WORD(int(next.year()));
    selectedDay.wMonth=WORD(unsigned(next.month()));
    selectDay(std::min<int>(selectedDay.wDay,daysInMonth(selectedDay)));
}

void SettingsWindow::selectDay(int day){
    if(day<1||day>daysInMonth(selectedDay))return;
    selectedDay.wDay=WORD(day);
    confirmDelete=false;
    updateDateActions();
    InvalidateRect(child(DateGrid),nullptr,FALSE);
    InvalidateRect(hwnd,nullptr,FALSE);
}

bool SettingsWindow::dateGridInput(UINT msg,WPARAM wp,LPARAM lp){
    if(msg==WM_LBUTTONDOWN||msg==WM_LBUTTONDBLCLK){
        SetFocus(child(DateGrid));
        const int x=GET_X_LPARAM(lp),y=GET_Y_LPARAM(lp);
        if(x<0||x>=px(238)||y<px(24)||y>=px(198))return true;
        const int col=std::min(6,x*7/px(238));
        const int row=std::min(5,(y-px(24))*6/(px(198)-px(24)));
        selectDay(1+row*7+col-monthStart(selectedDay));
        return true;
    }
    if(msg==WM_MOUSEWHEEL){
        changeMonth(-(GET_WHEEL_DELTA_WPARAM(wp)/WHEEL_DELTA)*(GetKeyState(VK_SHIFT)<0?12:1));
        return true;
    }
    if(msg!=WM_KEYDOWN)return false;
    using namespace std::chrono;
    int step=0;
    switch(wp){
    case VK_LEFT:step=-1;break;
    case VK_RIGHT:step=1;break;
    case VK_UP:step=-7;break;
    case VK_DOWN:step=7;break;
    case VK_HOME:dateCommand(DateToday);return true;
    case VK_PRIOR:case VK_NEXT:dateCommand(wp==VK_PRIOR?DatePrevious:DateNext);return true;
    case VK_RETURN:case VK_SPACE:SetFocus(dateTitle);return true;
    default:return false;
    }
    const year_month_day target{sys_days{monthOf(selectedDay)/int(selectedDay.wDay)}+days{step}};
    if(!widgets::validDate(int(target.year()),int(unsigned(target.month())),int(unsigned(target.day()))))return true;
    selectedDay.wYear=WORD(int(target.year()));selectedDay.wMonth=WORD(unsigned(target.month()));
    selectDay(int(unsigned(target.day())));
    return true;
}

void SettingsWindow::updateDateActions(){
    auto& dates=app.desk.state.dates;
    int row=int(SendMessageW(dateList,LB_GETCURSEL,0,0));
    bool selected=row>=0&&row<int(dates.size())&&editingDate<0;
    const auto name=dateName();
    const widgets::SpecialDate item{selectedDay.wYear,selectedDay.wMonth,selectedDay.wDay,name};
    const bool duplicate=std::find(dates.begin(),dates.end(),item)!=dates.end();
    const bool capacity=editingDate>=0||dates.size()<widgets::maxDates;
    caption(child(DateSave),!capacity?L"已达上限":editingDate>=0?L"保存更改":duplicate?L"已添加":L"添加日期");
    caption(child(DateRemove),confirmDelete?L"确认删除":L"删除");
    EnableWindow(child(DateSave),app.desk.awake&&!name.empty()&&capacity&&!duplicate);
    EnableWindow(child(DateRemove),selected);
    EnableWindow(child(DateEdit),selected);
    EnableWindow(dateList,editingDate<0);
    const auto label=std::to_wstring(item.year)+L" 年 "+std::to_wstring(item.month)+L" 月 "+
        std::to_wstring(item.day)+L" 日";
    caption(child(DateGrid),label.c_str());
}

void SettingsWindow::dateCommand(int id){
    if(!ready||widgetPane!=Dates||page!=Widgets||!app.desk.awake)return;
    auto& dates=app.desk.state.dates;
    int row=int(SendMessageW(dateList,LB_GETCURSEL,0,0));
    if(id==DatePrevious||id==DateNext){
        changeMonth((id==DatePrevious?-1:1)*(GetKeyState(VK_SHIFT)<0?12:1));return;
    }
    if(id==DateToday){GetLocalTime(&selectedDay);selectDay(selectedDay.wDay);return;}
    if(id==DateGrid){SetFocus(dateTitle);return;}
    if(id==DateCancel){resetDateEditor();SetFocus(dateTitle);return;}
    if(id==DateEdit||id==DateRemove){
        if(row<0||row>=int(dates.size())||editingDate>=0)return;
        if(id==DateEdit){
            confirmDelete=false;
            editingDate=row;
            const auto& d=dates[row];
            selectedDay.wYear=WORD(d.year);selectedDay.wMonth=WORD(d.month);selectedDay.wDay=WORD(d.day);
            SetWindowTextW(dateTitle,d.title.c_str());
            sync();
            InvalidateRect(child(DateGrid),nullptr,FALSE);
            SetFocus(dateTitle);
            SendMessageW(dateTitle,EM_SETSEL,0,-1);
            return;
        }
        if(!confirmDelete){confirmDelete=true;updateDateActions();return;}
        dates.erase(dates.begin()+row);
    }else if(id==DateSave){
        updateDateActions();
        if(!IsWindowEnabled(child(DateSave)))return;
        widgets::SpecialDate item{selectedDay.wYear,selectedDay.wMonth,selectedDay.wDay,dateName()};
        if(editingDate<0)dates.push_back(item);
        else if(editingDate<int(dates.size()))dates[editingDate]=item;
        else return;
        std::stable_sort(dates.begin(),dates.end(),[](const auto& a,const auto& b){return dateKey(a)<dateKey(b);});
        row=int(std::find(dates.begin(),dates.end(),item)-dates.begin());
    }else return;
    app.desk.cards[int(widgets::Kind::Calendar)].dirty=true;
    app.desk.save();
    const auto current=selectedDay;
    resetDateEditor();
    selectedDay=current;
    if(!dates.empty())SendMessageW(dateList,LB_SETCURSEL,std::min(row,int(dates.size())-1),0);
    selectDay(selectedDay.wDay);
    SetFocus(dateTitle);
}

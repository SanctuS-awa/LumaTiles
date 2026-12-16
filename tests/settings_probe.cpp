#include "../src/DockShell.h"
#include "../src/widgets/Storage.h"
#include "../src/widgets/TaskTint.h"
#include "WindowCapture.h"
#include <commctrl.h>
#include <shellapi.h>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>

// Exercise the shipping controls without injecting keyboard or pointer input.
// Only HWNDs belonging to the child that uses this private data directory qualify.
namespace {
namespace fs = std::filesystem;
constexpr auto settingsClass = L"LumaTiles.Settings";
constexpr auto dockClass = L"LumaDock.Window";
constexpr auto cardClass = L"LumaWidgets.Card";
constexpr PCWSTR cards[] = {L"LumaWidgets.Clock", L"LumaWidgets.Calendar",
    L"LumaWidgets.Tasks", L"LumaWidgets.Weather", L"LumaWidgets.Music",
    L"LumaWidgets.System.5", L"LumaWidgets.Battery.6", L"LumaWidgets.Clock.7", L"LumaWidgets.Weather.8"};
constexpr int primary[]={0,1,3,5,4};
constexpr int stackCount=4;
constexpr unsigned clockBit=1,agendaBit=2,weatherBit=4,devicesBit=8,musicBit=16;
constexpr unsigned initialGroups=clockBit|agendaBit|weatherBit|musicBit;
constexpr unsigned allGroups=initialGroups|devicesBit;
constexpr int listId = 1100, up = 1101, down = 1102, unpin = 1103;
constexpr int glass = 20, wallpaperMode = 40;
constexpr int appearancePage = 1200, dockPage = 1201, pinsPage = 1202, widgetsPage = 1203;
constexpr int clockPreview = 1210, dockPreview = 1211;
constexpr int dockScale = 10, widgetScale = 400, hideDock = 1220;
constexpr int lightTheme = 1231, purple = 1241, back = 1250, forward = 1251, search = 1252;
constexpr int quit = 7, done = 1113, zoom = 1253;
constexpr int taskTint = 216;
constexpr int general=1300,catalog=1301,profiles=1302,sizes=1303,dates=1304;
constexpr int finishEditing=1305,widthChoice=1310;
constexpr int detailRow=1400,loginStart=1406,detailBack=1410,detailShown=1411,detailStack=1412;
constexpr int personalRow=1450,personalSwitch=1460,accessory=1470,previewCard=1471,compareBefore=1472,personalWidth=1480;
constexpr int compact=1413,expanded=1414,undoLayout=1416,tileGlass=1420,followGlass=1421,tileInk=1422;
constexpr int weatherSettings=244,detailAction=1415,detailClock=1430,weatherInfo=1444,previousClock=5144;
constexpr int libraryId=5000,groupId=5100,changePage=5140,layoutName=5050,layoutSave=5051;
constexpr auto libraryClass=L"LumaTiles.Library";
constexpr int dateGrid = 1320, datePrevious = 1321, dateNext = 1322, dateToday = 1323;
constexpr int dateTitle = 1324, dateSave = 1325, dateCancel = 1326, dateList = 1327;
constexpr int dateRemove = 1328, dateEdit = 1329;
constexpr auto task = L"保留这条提醒事项";
std::ofstream logFile;

void note(const std::string& text) {
    std::cout << text << std::endl;
    if (logFile.is_open()) logFile << text << std::endl;
}
void check(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

struct Child {
    HANDLE process{};
    DWORD pid{};
    fs::path folder;
    Child(const fs::path& exe, const fs::path& dir, bool openSettings = true):folder(dir) {
        std::wstring command = L"\"" + exe.wstring() + L"\" \"--data-dir=" +
                               dir.wstring() + L"\" --test --defer-weather";
        if(openSettings)command += L" --settings";
        STARTUPINFOW si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        check(CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0,
                             nullptr, exe.parent_path().c_str(), &si, &pi) != FALSE, "start LumaTiles");
        CloseHandle(pi.hThread);
        process = pi.hProcess;
        pid = pi.dwProcessId;
    }
    Child(const Child&) = delete;
    Child& operator=(const Child&) = delete;
    ~Child() {
        if (auto host = dockWindow()) {
            PostMessageW(host, WM_CLOSE, 0, 0);
            WaitForSingleObject(process, 5000);
        }
        CloseHandle(process);
    }
    bool owns(HWND w) const {
        DWORD id{};
        return w && GetWindowThreadProcessId(w, &id) && pid == id &&
               WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    }
    HWND window(PCWSTR cls, PCWSTR title = nullptr, HWND after = nullptr, bool visibleOnly = true) const {
        while ((after = FindWindowExW(nullptr, after, cls, title)))
            if (owns(after) && (!visibleOnly || IsWindowVisible(after))) return after;
        return nullptr;
    }
    // The notification icon still dispatches to the same HWND when the Dock is hidden.
    HWND dockWindow() const { return window(dockClass, nullptr, nullptr, false); }
    void until(const char* what, auto condition) const {
        const auto deadline = GetTickCount64() + 12000;
        do {
            if (condition()) return;
            check(WaitForSingleObject(process, 30) == WAIT_TIMEOUT, "unexpected exit");
        } while (GetTickCount64() < deadline);
        throw std::runtime_error(std::string("timeout: ") + what);
    }
    void exited() const {
        DWORD status{};
        check(WaitForSingleObject(process, 8000) == WAIT_OBJECT_0 &&
              GetExitCodeProcess(process, &status) && status == 0, "expected clean exit");
    }
    LRESULT send(HWND w, UINT msg, WPARAM wp = 0, LPARAM lp = 0) const {
        DWORD_PTR result{};
        check(owns(w) && SendMessageTimeoutW(w, msg, wp, lp, SMTO_BLOCK | SMTO_ABORTIFHUNG,
                                             4000, &result), "send to test window");
        return LRESULT(result);
    }
    HWND visibleControl(int id) const {
        const HWND w = GetDlgItem(window(settingsClass), id);
        if (!owns(w) || !IsWindowVisible(w))
            throw std::runtime_error("missing or hidden control " + std::to_string(id));
        return w;
    }
    HWND control(int id) const {
        HWND w = visibleControl(id);
        if (!IsWindowEnabled(w)) throw std::runtime_error("disabled control " + std::to_string(id));
        return w;
    }
    void click(int id) const { send(control(id), BM_CLICK); }
    void key(int id, WPARAM vk) const {
        HWND w = control(id);
        const LPARAM bits = 1 | (LPARAM(MapVirtualKeyW(UINT(vk), MAPVK_VK_TO_VSC)) << 16) |
                            (vk == VK_RETURN ? 0 : 1 << 24);
        check(PostMessageW(w, WM_KEYDOWN, vk, bits) && PostMessageW(w, WM_KEYUP, vk, bits | 0xc0000000u),
              "post key to test control");
    }
    int position(int id) const { return int(send(control(id), TBM_GETPOS)); }
    void slider(int id, int low, int high, int expected) const {
        HWND w = control(id);
        wchar_t cls[64]{};
        check(GetClassNameW(w, cls, 64) && !_wcsicmp(cls, TRACKBAR_CLASSW), "native trackbar");
        check(send(w, TBM_GETRANGEMIN) == low && send(w, TBM_GETRANGEMAX) == high &&
              position(id) == expected, "slider range and position");
    }
    void setByKey(int id, WPARAM vk, int expected) const {
        key(id, vk);
        until("trackbar key updates position", [&] { return position(id) == expected; });
    }
    void setGlass(int percent) const {
        HWND w = control(glass);
        RECT track{}, panel{};
        check(GetClientRect(w,&track)&&GetClientRect(window(settingsClass),&panel),"glass track bounds");
        const int pad=MulDiv(16,panel.right,836);
        const LPARAM p=MAKELPARAM(pad+MulDiv(track.right-2*pad,percent,100),track.bottom/2);
        send(w,WM_LBUTTONDOWN,MK_LBUTTON,p);
        send(w,WM_LBUTTONUP,0,p);
        slider(glass,0,100,percent);
    }
    void pane(int selected)const{
        click(selected);
        for(int id : {general,catalog,profiles,sizes,dates})
            check(send(control(id),BM_GETCHECK)==(id==selected?BST_CHECKED:BST_UNCHECKED),
                  "widget pane selection");
        for(int id : {200,widthChoice,dateGrid,dateTitle}){
            HWND w=GetDlgItem(window(settingsClass),id);
            const int paneId=id==200?general:id==widthChoice?sizes:dates;
            check(owns(w)&&bool(IsWindowVisible(w))==(paneId==selected),"unexpected widget pane visibility");
        }
        const auto host=window(settingsClass);
        check(!GetDlgItem(host,1306)&&!GetDlgItem(host,202),"redundant stack pane or single reminder switch");
        const bool editing=selected==catalog||selected==profiles;
        const auto library=GetDlgItem(host,libraryId);
        check(!window(libraryClass,nullptr,nullptr,false),"unexpected top-level library window");
        check(bool(IsWindowVisible(GetDlgItem(host,finishEditing)))==editing,"incorrect Done visibility");
        check(bool(library&&IsWindowVisible(library))==editing,"incorrect library visibility");
        if(editing){
            check(owns(library)&&GetParent(library)==host&&GetAncestor(library,GA_ROOT)==host&&
                (GetWindowLongPtrW(library,GWL_STYLE)&WS_CHILD)&&
                FindWindowExW(host,nullptr,libraryClass,nullptr)==library,"editor is not embedded in settings");
            check(bool(IsWindowVisible(GetDlgItem(library,layoutName)))==(selected==profiles),"profile edit visibility");
            check(bool(IsWindowVisible(GetDlgItem(library,layoutSave)))==(selected==profiles),"profile save visibility");
            widgets::State state;
            check(widgets::loadState(folder,state)&&state.stacks.size()==stackCount,"load pairing preferences");
            for(int i=0;i<stackCount;++i){
                const HWND w=GetDlgItem(library,groupId+i);
                check(owns(w)&&IsWindowEnabled(w)&&bool(IsWindowVisible(w))==(selected==catalog),"stacking switch");
                const auto& group=state.stacks[i];
                check(send(w,BM_GETCHECK)==(group.enabled?BST_CHECKED:BST_UNCHECKED),"pairing preference");
                const auto button=GetDlgItem(library,changePage+i);
                if(i==2)check(!button,"weather already has page arrows");
                else check(owns(button)&&bool(IsWindowVisible(button))==
                    (selected==catalog&&(!group.enabled||group.pageCount()<2||group.hasCountdown())),
                    "fixed page selector visibility");
            }
            check(!GetDlgItem(library,groupId+stackCount),"music has no stack switch");
            for(int id:{5122,5123,5128}){
                const HWND w=GetDlgItem(library,id);
                check(owns(w)&&bool(IsWindowVisible(w))==(selected==catalog),"fixed weather controls");
            }
            for(int id:{5010,5020,5030,5110,5120,5121,5124,5125,5126,5127})
                check(!GetDlgItem(library,id),"obsolete custom stack or individual add control");
        }
    }
    LPARAM previewPoint(HWND w, int xPercent, int yPercent) const {
        RECT r{};
        check(owns(w) && GetClientRect(w, &r) && !IsRectEmpty(&r), "preview client area");
        return MAKELPARAM(MulDiv(r.right, xPercent, 100), MulDiv(r.bottom, yPercent, 100));
    }
    void pressClock() const {
        HWND w = control(clockPreview);
        auto point = previewPoint(w, 58, 50);
        auto pressure = [&] {
            check(owns(w) && IsWindowVisible(w), "clock preview disappeared");
            return INT_PTR(GetPropW(w, L"GlassPressure"));
        };
        for (const auto finish : {WM_LBUTTONUP, WM_CANCELMODE, WM_LBUTTONUP}) {
            const auto start = GetTickCount64();
            send(w, WM_LBUTTONDOWN, MK_LBUTTON, point);
            Sleep(400);
            const auto held = pressure();
            note("hit right="+std::to_string(INT_PTR(GetPropW(w,L"PreviewHit")))+
                " pointer="+std::to_string(LOWORD(point))+
                " capture="+std::to_string(INT_PTR(GetPropW(w,L"PreviewGrab"))));
            send(w, finish, 0, point);
            const auto release = GetTickCount64();
            Sleep(400);
            const auto released = pressure();
            note("Clock preview pressure held=" + std::to_string(held) +
                 " released=" + std::to_string(released) +
                 " finish=" + (finish == WM_CANCELMODE ? "cancel" : "up") +
                 " held_ms=" + std::to_string(release-start) +
                 " released_ms=" + std::to_string(GetTickCount64()-release));
            check(held > 90 && released == 0, "off-center clock press and release");
        }
        note("PASS glass clock responds to repeated off-center presses and settles after release and cancellation");
    }
    void dragDock(bool cancel) const {
        HWND w = control(dockPreview);
        send(w, WM_LBUTTONDOWN, MK_LBUTTON, previewPoint(w, 50, 78));
        for (int y = 70; y >= 22; y -= 8) {
            Sleep(20);
            send(w, WM_MOUSEMOVE, MK_LBUTTON, previewPoint(w, 50, y));
        }
        if (cancel) send(w, WM_CANCELMODE);
        else send(w, WM_LBUTTONUP, 0, previewPoint(w, 50, 22));
    }
    int clickScale() const {
        HWND w = control(dockScale);
        // Stay between legacy presets, which use the old size field on disk.
        auto point = previewPoint(w, 25, 50);
        send(w, WM_LBUTTONDOWN, MK_LBUTTON, point);
        send(w, WM_LBUTTONUP, 0, point);
        int result = position(dockScale);
        check(result > 70 && result < 100, "track click should shrink icons");
        return result;
    }
    int dragScale(bool cancel) const {
        HWND w = control(dockScale);
        const int before = position(dockScale);
        send(w, WM_LBUTTONDOWN, MK_LBUTTON, previewPoint(w, 25, 50));
        for (int x = 30; x <= 80; x += 10) {
            Sleep(20);
            send(w, WM_MOUSEMOVE, MK_LBUTTON, previewPoint(w, x, 50));
        }
        const int live = position(dockScale);
        if (cancel) send(w, WM_CANCELMODE);
        else send(w, WM_LBUTTONUP, 0, previewPoint(w, 80, 50));
        const int result = position(dockScale);
        check(live > 100 && live < 140, "trackbar live drag");
        check(result == (cancel ? before : live), "trackbar drag cancel or commit");
        return result;
    }
    void verifyMode(int expected) const {
        for (int i = 0; i < 3; ++i)
            check(send(control(wallpaperMode + i), BM_GETCHECK) ==
                  (i == expected ? BST_CHECKED : BST_UNCHECKED), "wallpaper mode selection");
    }
    void verifyColors() const {
        for (int id = 1230; id <= 1232; ++id)
            check(send(control(id), BM_GETCHECK) == (id == lightTheme ? BST_CHECKED : BST_UNCHECKED),
                  "light theme selection");
        for (int id = 1240; id <= 1247; ++id)
            check(send(control(id), BM_GETCHECK) == (id == purple ? BST_CHECKED : BST_UNCHECKED),
                  "purple accent selection");
    }
    void select(std::initializer_list<int> rows) const {
        HWND list = control(listId);
        check(send(list, LB_SETSEL, FALSE, -1) != LB_ERR, "clear selection");
        for (int i : rows) check(send(list, LB_SETSEL, TRUE, i) != LB_ERR, "select row");
        check(send(list, LB_GETSELCOUNT) == LRESULT(rows.size()), "multi-selection");
        send(window(settingsClass), WM_COMMAND, MAKEWPARAM(listId, LBN_SELCHANGE), LPARAM(list));
    }
    void ready() const {
        until("single settings window, Dock and page navigation", [&] {
            HWND settings = window(settingsClass);
            if (!settings || !dockWindow() || window(settingsClass, nullptr, settings)) return false;
            HWND nav = GetDlgItem(settings, appearancePage);
            return owns(nav) && IsWindowVisible(nav);
        });
    }
    void verifyPage(int active) const {
        HWND panel = window(settingsClass);
        for (int id : {appearancePage, dockPage, pinsPage, widgetsPage, quit, done, search}) control(id);
        for (int id : {back, forward}) visibleControl(id);
        auto verify = [&](int page, std::initializer_list<int> ids) {
            for (int id : ids) {
                HWND w = GetDlgItem(panel, id);
                if (!owns(w) || (IsWindowVisible(w) != FALSE) != (page == active))
                    throw std::runtime_error("wrong visibility for control " + std::to_string(id) +
                                             " on page " + std::to_string(active));
            }
        };
        verify(appearancePage, {8, glass, 40, 41, 42, clockPreview,
                                1230, lightTheme, 1232, 1240, purple, 1242, 1243, 1244, 1245, 1246, 1247});
        verify(dockPage, {5, dockScale, 30, 31, 32, dockPreview, hideDock});
        verify(pinsPage, {3, 4, listId, up, down, unpin});
        verify(widgetsPage, {general, catalog, profiles, sizes, dates, 240, 200, 201, 239, 203, 204, 205, 206, 208, loginStart,
                             213, 300, 301, 302, widgetScale, detailRow, detailRow+1, detailRow+2, detailRow+3, detailRow+4,
                             personalRow,personalRow+1,personalRow+2,personalSwitch,personalSwitch+1,personalSwitch+2});
        for (int id : {detailAction, detailClock, taskTint, accessory, previewCard, compareBefore, 1440, 1441}) {
            HWND w = GetDlgItem(panel, id);
            check(owns(w) && !IsWindowVisible(w), "detail controls leaked into summary");
        }
    }
    void searchAndHistory() const {
        HWND edit = control(search);
        wchar_t cls[64]{};
        check(GetClassNameW(edit, cls, 64) && !_wcsicmp(cls, L"EDIT"), "native search field");
        check(send(edit, WM_SETTEXT, 0, LPARAM(L"隐藏")) != 0, "type search query");
        check(IsWindowVisible(GetDlgItem(window(settingsClass), dockPage)) &&
              !IsWindowVisible(GetDlgItem(window(settingsClass), appearancePage)), "filter navigation");
        key(search, VK_RETURN);
        until("search opens Dock settings", [&] {
            return IsWindowVisible(GetDlgItem(window(settingsClass), hideDock));
        });
        send(window(settingsClass), WM_NULL);
        check(send(edit, WM_GETTEXTLENGTH) == 0, "clear search on navigation");
        verifyPage(dockPage);
        click(back);
        verifyPage(appearancePage);
        click(forward);
        verifyPage(dockPage);
        note("PASS search for hide in Chinese, Enter, Back and Forward");
    }
    void navigate(int page, bool enter = false) const {
        if (enter) {
            // Deliver Enter only to the test button; never inject global modifiers.
            HWND button = control(page);
            check(PostMessageW(button, WM_KEYDOWN, VK_RETURN, 1) != FALSE, "Enter on navigation button");
            constexpr int markers[] = {20, 10, listId, 200};
            until("Enter switches page", [&] {
                return IsWindowVisible(GetDlgItem(window(settingsClass), markers[page - appearancePage]));
            });
            send(window(settingsClass), WM_NULL);
        } else click(page);
        verifyPage(page);
    }
    void pins(int rows) const {
        navigate(pinsPage);
        until("visible pins list with expected row count", [&] {
            return send(control(listId), LB_GETCOUNT) == rows;
        });
    }
    void closeSettings() const {
        send(window(settingsClass), WM_CLOSE);
        until("close settings only", [&] { return !window(settingsClass); });
        send(dockWindow(), WM_NULL);
    }
    void openFromTray() const {
        send(dockWindow(), WM_APP + 10, 0, MAKELPARAM(NIN_SELECT, 1));
        ready();
    }
    void verifyVisibility(bool hidden) const {
        check(send(control(hideDock), BM_GETCHECK) == (hidden ? BST_CHECKED : BST_UNCHECKED),
              "Dock hidden switch");
        check(!GetDlgItem(window(settingsClass), 1221),"unexpected second visibility switch");
        check((IsWindowEnabled(visibleControl(dockPreview)) != FALSE) == !hidden &&
              (IsWindowVisible(GetDlgItem(window(settingsClass),9)) != FALSE) == !hidden,
              "preview and reveal availability");
    }
};

void corners(const Child& app, const fs::path& capture={}) {
    const auto panel=app.window(settingsClass);
    RECT rect{};
    check(app.owns(panel)&&GetWindowRect(panel,&rect),"missing settings bounds");
    const int width=rect.right-rect.left,height=rect.bottom-rect.top;
    HRGN region=CreateRectRgn(0,0,0,0);
    check(region&&GetWindowRgn(panel,region)==COMPLEXREGION,"missing rounded window region");
    const auto inside=PtInRegion(region,width/2,height/2)&&PtInRegion(region,1,height/2)
                   &&PtInRegion(region,width/2,1);
    bool outside=true;
    for(int x:{1,width-2})for(int y:{1,height-2}){
        POINT p{rect.left+x,rect.top+y};
        outside=outside&&!PtInRegion(region,x,y)&&WindowFromPoint(p)!=panel&&
                         app.send(panel,WM_NCHITTEST,0,MAKELPARAM(p.x,p.y))==HTNOWHERE;
    }
    DeleteObject(region);
    check(inside&&outside,"corner hit test or straight edge mismatch");
    note("PASS four corners excluded, straight edges retained at "+std::to_string(width)+"x"+std::to_string(height));
    if(!capture.empty()){
        Sleep(580);
        const auto shot=window_probe::capture(app,panel,capture);
        note("WGC corner alpha "+std::to_string(shot.pixels[3])+", "+std::to_string(shot.pixels.back()));
    }
}

// Non-input Win32 desktops have no WGC compositor surface. This optional
// path asks only the probe's own Settings HWND to paint itself and its
// children. The ordinary --capture pass still checks composited pixels.
void printSettings(const Child& app,const fs::path& file){
    const auto panel=app.window(settingsClass);
    RECT bounds{};
    check(app.owns(panel)&&GetClientRect(panel,&bounds)&&!IsRectEmpty(&bounds),"settings print bounds");
    const int w=bounds.right,h=bounds.bottom;
    check(w<=4096&&h<=4096,"oversized test window");
    std::vector<BYTE> pixels(size_t(w)*h*4);
    BITMAPINFO info{};
    info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=w;info.bmiHeader.biHeight=-h;
    info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
    HDC dc=CreateCompatibleDC(nullptr);
    void* memory{};
    HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&memory,nullptr,0);
    HRGN clip=CreateRectRgn(0,0,0,0);
    const bool available=dc&&bitmap&&memory&&clip&&GetWindowRgn(panel,clip)==COMPLEXREGION;
    bool printed=false;
    if(available){
        auto previous=SelectObject(dc,bitmap);
        printed=app.owns(panel)&&PrintWindow(panel,dc,PW_CLIENTONLY)&&app.owns(panel);
        GdiFlush();
        if(printed){
            std::memcpy(pixels.data(),memory,pixels.size());
            // GDI draws BGRX. The actual Win32 region supplies coverage.
            for(int y=0;y<h;++y)for(int x=0;x<w;++x)
                pixels[(size_t(y)*w+x)*4+3]=PtInRegion(clip,x,y)?255:0;
        }
        SelectObject(dc,previous);
    }
    if(clip)DeleteObject(clip);
    if(bitmap)DeleteObject(bitmap);
    if(dc)DeleteDC(dc);
    check(printed,"PrintWindow failed for settings");
    auto wic=winrt::create_instance<IWICImagingFactory>(CLSID_WICImagingFactory);
    winrt::com_ptr<IWICStream> stream;
    winrt::check_hresult(wic->CreateStream(stream.put()));
    winrt::check_hresult(stream->InitializeFromFilename(file.c_str(),GENERIC_WRITE));
    winrt::com_ptr<IWICBitmapEncoder> png;
    winrt::check_hresult(wic->CreateEncoder(GUID_ContainerFormatPng,nullptr,png.put()));
    winrt::check_hresult(png->Initialize(stream.get(),WICBitmapEncoderNoCache));
    winrt::com_ptr<IWICBitmapFrameEncode> frame;
    winrt::check_hresult(png->CreateNewFrame(frame.put(),nullptr));
    winrt::check_hresult(frame->Initialize(nullptr));
    winrt::check_hresult(frame->SetSize(w,h));
    auto format=GUID_WICPixelFormat32bppBGRA;
    winrt::check_hresult(frame->SetPixelFormat(&format));
    check(format==GUID_WICPixelFormat32bppBGRA,"settings PNG format");
    winrt::check_hresult(frame->WritePixels(h,w*4,UINT(pixels.size()),pixels.data()));
    winrt::check_hresult(frame->Commit());
    winrt::check_hresult(png->Commit());
    note("PASS printed owned settings HWND "+file.filename().string());
}

void exerciseStackVisibility(const Child& app){
    // Start from the visible analog clock. Visit both real settings panes so
    // one checkbox can never accidentally stand in for the other.
    auto verify=[&](bool stacked,bool visible,bool digital){
        app.until("clock switches and windows agree",[&]{
            widgets::State s;
            if(!widgets::loadState(app.folder,s)||s.stacks.size()!=stackCount||s.stacked(0)!=stacked)return false;
            const bool first=visible&&!digital,second=visible&&digital;
            return s.stacks[0].active==int(digital)&&s.stacks[0].pageCount()==2&&
                   s.slot(0).visible==first&&s.slot(7).visible==second&&
                   bool(app.window(cardClass,cards[0]))==first&&bool(app.window(cardClass,cards[7]))==second;
        });
    };
    auto setStack=[&](bool stacked,bool visible,bool digital){
        app.pane(catalog);
        auto w=GetDlgItem(app.control(libraryId),groupId);
        app.send(w,BM_CLICK);
        verify(stacked,visible,digital);
        check(app.send(w,BM_GETCHECK)==(stacked?BST_CHECKED:BST_UNCHECKED),"stack switch did not update");
        app.pane(general);
        check(app.send(app.control(200),BM_GETCHECK)==(visible?BST_CHECKED:BST_UNCHECKED),"pairing altered clock visibility");
    };
    setStack(false,true,false);
    app.pane(catalog);
    const auto button=GetDlgItem(app.control(libraryId),changePage);
    check(IsWindowVisible(button)&&IsWindowEnabled(button),"pinned clock selector unavailable");
    app.send(button,BM_CLICK);
    verify(false,true,true);
    app.pane(general);
    app.click(200);
    verify(false,false,true);
    check(app.send(app.control(200),BM_GETCHECK)==BST_UNCHECKED,"hidden clock still checked");
    setStack(true,false,true);
    setStack(false,false,true);
    app.click(200);
    verify(false,true,true);
    setStack(true,true,true);
    app.click(detailRow);app.click(detailClock);app.click(detailBack);
    verify(true,true,false);
    note("PASS independent visibility and pairing controls in General and Smart Stacks");
}

void exerciseDetails(const Child& app,bool shots){
    const auto host=app.window(settingsClass);
    auto expectWeather=[&](const char* message,auto predicate){
        app.until(message,[&]{
            widgets::State state;
            return widgets::loadState(app.folder,state)&&state.stacks.size()==stackCount&&predicate(state);
        });
    };
    for(int i:{0,1,3,4,5,6,7}){
        app.click(i<5?detailRow+i:personalRow+i-5);
        check(app.window(settingsClass)==host&&app.control(detailBack)&&app.visibleControl(detailShown),
              "component detail should remain inside Settings");
        auto preview=app.control(previewCard);
        constexpr int kinds[]={0,1,3,5,4,7,8,9};
        app.until("preview uses selected widget content",[&]{
            return INT_PTR(GetPropW(preview,L"PreviewKind"))==kinds[i]+1;
        });
        if(i==3){
            app.click(accessory);
            expectWeather("accessory battery display is opt-in",[](const widgets::State& s){return s.accessoryPower;});
            app.click(accessory);
        }
        if(i>=5)check(app.send(app.control(detailShown),BM_GETCHECK)==BST_UNCHECKED,
                      "preview enabled a previously hidden widget");
        app.click(detailBack);
        check(app.send(app.control(general),BM_GETCHECK)==BST_CHECKED,"detail did not return to General");
    }
    app.click(detailRow+2);
    check(app.control(detailAction)&&app.control(weatherInfo),"missing weather actions inside detail");
    app.click(detailBack);
    app.navigate(appearancePage);
    check(app.send(app.control(search),WM_SETTEXT,0,LPARAM(L"开机自启"))!=0,"look up login preference");
    app.key(search,VK_RETURN);
    app.until("startup search opens General with isolated switch disabled",[&]{
        const auto login=GetDlgItem(host,loginStart);
        return IsWindowVisible(login)&&!IsWindowEnabled(login)&&
               app.send(app.control(general),BM_GETCHECK)==BST_CHECKED;
    });
    note("PASS startup preference is searchable and isolated tests cannot edit it");
    app.navigate(appearancePage);
    // Route the real menu command through the weather HWND owned by this
    // fixture. Keep the city field empty so the test makes no requests.
    app.send(app.window(cardClass,cards[3]),WM_COMMAND,weatherSettings);
    app.until("weather menu routes directly to its settings",[&]{
        return host==app.window(settingsClass)&&IsWindowVisible(GetDlgItem(host,weatherInfo))&&
               IsWindowVisible(GetDlgItem(host,detailAction))&&!app.window(L"#32770");
    });
    note("PASS weather menu opens the weather detail in place without a city dialog");
    check(app.send(app.control(detailShown),BM_GETCHECK)==BST_CHECKED&&
          app.send(app.control(detailStack),BM_GETCHECK)==BST_CHECKED&&
          app.send(app.control(expanded),BM_GETCHECK)==BST_CHECKED,"initial weather detail state");
    if(shots)corners(app,app.folder/L"weather-detail.png");
    app.click(detailShown);
    expectWeather("hide only weather in detail",[&](const widgets::State& s){
        return !s.slot(3).visible&&!s.slot(8).visible&&s.slot(0).visible&&s.slot(4).visible&&
            s.stacked(3)&&!app.window(cardClass,cards[3])&&!app.window(cardClass,cards[8]);
    });
    app.click(detailShown);
    app.click(detailStack);
    expectWeather("disable weather stacking without a second card",[&](const widgets::State& s){
        return !s.stacked(3)&&s.slot(3).visible&&!s.slot(8).visible&&
               app.window(cardClass,cards[3])&&!app.window(cardClass,cards[8]);
    });
    app.click(detailStack);
    app.slider(tileGlass,0,100,100);
    app.setByKey(tileGlass,VK_HOME,0);
    app.click(tileInk+2);
    expectWeather("weather material and ink do not affect other widgets",[](const widgets::State& s){
        return s.stacked(3)&&s.tileGlass[3]==0&&s.tileInk[3]==1&&s.inkMode==0&&
            s.tileGlass[0]==-1&&s.tileInk[0]==-1;
    });
    const auto preview=app.control(previewCard);
    const auto compare=app.control(compareBefore);
    auto waitPreview=[&](int glassPercent,int ink){
        app.until("material and ink comparison updates the real card preview",[&]{
            return INT_PTR(GetPropW(preview,L"PreviewMaterial"))==glassPercent+1&&
                   INT_PTR(GetPropW(preview,L"PreviewInk"))==ink+1;
        });
    };
    waitPreview(0,1);
    app.send(compare,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(15,10));
    waitPreview(100,0);
    expectWeather("comparison did not overwrite the saved style",[](const widgets::State& s){
        return s.tileGlass[3]==0&&s.tileInk[3]==1;
    });
    app.send(compare,WM_CANCELMODE);
    waitPreview(0,1);
    app.click(followGlass);
    app.click(tileInk);
    expectWeather("weather follows the global material and ink again",[](const widgets::State& s){
        return s.tileGlass==widgets::State::inheritStyle&&s.tileInk==widgets::State::inheritStyle;
    });
    app.click(compact);
    expectWeather("resize the whole weather group in one place",[](const widgets::State& s){
        return !s.wideAt(3)&&!s.wideAt(8);
    });
    app.click(detailBack);
    app.click(undoLayout);
    expectWeather("undo restores both weather widths",[](const widgets::State& s){
        return s.wideAt(3)&&s.wideAt(8)&&s.stacked(3)&&s.slot(3).visible;
    });
    note("PASS eight detail pages, in-place comparison, weather visibility, stacking, local material and ink, resize and undo");
}

void exerciseClockTimer(const Child& app,bool shots){
    auto expectPage=[&](const char* what,int page,bool stacked){
        app.until(what,[&]{
            widgets::State s;
            if(!widgets::loadState(app.folder,s)||s.stacks.size()!=stackCount)return false;
            const auto& group=s.stacks.front();
            if(!group.hasCountdown()||group.pageCount()!=3||group.enabled!=stacked||group.active!=page)
                return false;
            for(int p=0;p<3;++p){
                const int index=group.members[p];
                const auto title=std::wstring(cards[0])+(index?L"."+std::to_wstring(index):L"");
                const auto w=app.window(cardClass,title.c_str());
                if(s.countdownAt(index)!=(p==2)||s.wideAt(index)||s.slot(index).visible!=(p==page)||
                   bool(w)!=(p==page))return false;
                if(p==page&&p==2&&!GetPropW(w,L"CountdownSeconds"))return false;
            }
            return true;
        });
    };
    app.click(detailRow);app.click(detailClock+2);app.click(detailBack);
    expectPage("enable countdown as the third clock page",2,true);
    app.pane(catalog);
    const auto library=app.control(libraryId);
    if(shots)corners(app,app.folder/L"time-group.png");
    auto change=[&](int id){
        const auto button=GetDlgItem(library,id);
        check(app.owns(button)&&IsWindowVisible(button)&&IsWindowEnabled(button),"missing time group control");
        app.send(button,BM_CLICK);
    };
    change(previousClock);
    expectPage("countdown to digital clock",1,true);
    change(changePage);
    expectPage("digital clock to countdown",2,true);
    change(groupId);
    expectPage("pin countdown without opening a second clock",2,false);
    app.pane(general);
    app.click(detailRow);
    app.click(detailClock);
    expectPage("choose analog clock inside the time detail",0,false);
    app.click(detailStack);
    expectPage("re-enable the three-page clock stack",0,true);
    app.click(detailBack);
    note("PASS countdown shares one square with both clock faces, switches in settings and can stay pinned");
}

void exerciseLibrary(const Child& app,const fs::path& dir,bool shots,bool print=false){
    auto host=app.window(settingsClass);
    const auto clockWindow=app.window(cardClass,cards[0]);
    app.click(240);
    app.until("edit desktop in place from General",[&]{
        return app.window(settingsClass)==host&&!IsWindowVisible(GetDlgItem(host,libraryId))&&
            app.send(app.control(general),BM_GETCHECK)==BST_CHECKED&&
            app.owns(clockWindow)&&GetPropW(clockWindow,L"WidgetEditing");
    });
    app.click(240);
    app.until("finish editing in place",[&]{
        return !GetPropW(clockWindow,L"WidgetEditing")&&app.window(settingsClass)==host;
    });
    note("PASS desktop editing starts and finishes directly in General");
    app.pane(catalog);
    check(!app.window(libraryClass,nullptr,nullptr,false),"fixed stacks spawned a floating editor");
    const auto library=app.control(libraryId);
    auto capture=[&](PCWSTR name){
        if(!shots)return;
        if(print){Sleep(480);printSettings(app,dir/name);}
        else corners(app,dir/name);
    };
    capture(L"library.png");
    app.pane(profiles);
    const auto field=GetDlgItem(library,layoutName);
    check(app.owns(field)&&app.send(field,EM_GETLIMITTEXT)==widgets::maxProfileName,"layout name field");
    constexpr auto name=L"日常桌面";
    check(app.send(field,WM_SETTEXT,0,LPARAM(name))!=0,"enter layout name");
    app.until("desktop enters edit mode",[&]{return app.owns(clockWindow)&&GetPropW(clockWindow,L"WidgetEditing");});
    app.click(1114);
    app.until("minimized settings retain the draft field",[&]{
        return IsIconic(host)&&app.owns(field)&&app.owns(library)&&!GetPropW(clockWindow,L"WidgetEditing");
    });
    app.send(host,WM_SYSCOMMAND,SC_RESTORE);
    app.until("restore embedded editor after minimize",[&]{
        return !IsIconic(host)&&IsWindowVisible(field)&&app.owns(field)&&app.owns(library)&&
               GetPropW(clockWindow,L"WidgetEditing");
    });
    note("PASS minimization suspends desktop editing and restores the embedded profile draft");
    app.pane(catalog);
    app.pane(profiles);
    wchar_t draft[widgets::maxProfileName+1]{};
    check(app.control(libraryId)==library&&GetDlgItem(library,layoutName)==field&&
          app.send(field,WM_GETTEXT,std::size(draft),LPARAM(draft))>0&&!wcscmp(draft,name),
          "lost profile draft on pane switch");
    check(PostMessageW(field,WM_KEYDOWN,VK_RETURN,1),"send Enter to the name field");
    app.until("Enter saves a named layout without closing settings",[&]{
        widgets::State state;
        return app.window(settingsClass)==host&&widgets::loadState(dir,state)&&!state.profiles.empty()&&
               state.profiles.back()==state.capture(name)&&app.send(field,WM_GETTEXTLENGTH)==0;
    });
    capture(L"layouts.png");
    // A duplicate cannot be silently discarded by Done. The user can
    // correct it and navigate away without losing the unsaved text.
    widgets::State saved;
    check(widgets::loadState(dir,saved),"load saved layout list");
    check(app.send(field,WM_SETTEXT,0,LPARAM(name))!=0,"set duplicate layout name");
    app.click(finishEditing);
    check(app.owns(field)&&IsWindowVisible(field)&&app.send(field,WM_GETTEXTLENGTH)>0,
          "Done discarded an invalid layout name");
    constexpr auto nextName=L"工作桌面";
    check(app.send(field,WM_SETTEXT,0,LPARAM(nextName))!=0,"change draft after duplicate");
    app.pane(general);
    check(app.send(app.control(search),WM_SETTEXT,0,LPARAM(L"保存布局"))!=0,"look up Save Layout");
    app.key(search,VK_RETURN);
    app.until("search for Save Layout reaches My Layouts",[&]{
        return app.send(app.control(profiles),BM_GETCHECK)==BST_CHECKED&&
               IsWindowVisible(GetDlgItem(host,libraryId));
    });
    const auto restoredField=GetDlgItem(app.control(libraryId),layoutName);
    check(app.send(restoredField,WM_GETTEXT,std::size(draft),LPARAM(draft))>0&&!wcscmp(draft,nextName),
          "lost profile draft after leaving the embedded editor");
    note("PASS searching for Save Layout reaches the correct tab with the original draft");
    app.click(finishEditing);
    app.until("Done returns to the general widget pane",[&]{
        widgets::State result;
        return app.window(settingsClass)==host&&!app.owns(restoredField)&&
            !app.window(libraryClass,nullptr,nullptr,false)&&
            app.send(app.control(general),BM_GETCHECK)==BST_CHECKED&&IsWindowVisible(GetDlgItem(host,240))&&
            widgets::loadState(dir,result)&&result.profiles.size()==saved.profiles.size()+1&&
            result.profiles.back()==result.capture(nextName);
    });
    app.verifyPage(widgetsPage);
    note("PASS Enter saves once, Done rejects duplicate names, retains the draft across tabs and saves before leaving");
}

void libraryOnly(const fs::path& exe,const fs::path& dir){
    widgets::State seed;
    auto work=seed.capture(L"专注工作");
    work.slots[0].visible=work.slots[3].visible=work.slots[4].visible=false;
    work.zoom=90;work.locked=true;
    seed.profiles.push_back(work);
    check(widgets::saveState(dir,seed),"seed gallery test");
    Child app(exe,dir);
    app.ready();
    app.verifyPage(widgetsPage);
    app.navigate(appearancePage);
    app.click(lightTheme);
    app.navigate(widgetsPage);
    exerciseLibrary(app,dir,true,true);
    app.navigate(appearancePage);
    app.click(1232);
    app.navigate(widgetsPage);
    app.pane(catalog);
    Sleep(480);
    printSettings(app,dir/L"library-dark.png");
    app.click(finishEditing);
    app.send(app.dockWindow(),WM_CLOSE);
    app.exited();
}

using Widths = std::array<bool,3>;

void verifyWidths(const Child& app,const fs::path& dir,const Widths& expected) {
    app.until("saved width choices match controls and visible windows",[&]{
        widgets::State s;
        if(!widgets::loadState(dir,s)||s.stacks.size()!=4||s.extras.size()!=4)return false;
        if(s.wideAt(0)||s.wideAt(7)||!s.wideAt(4))return false;
        for(int i=0;i<int(expected.size());++i){
            const int group=s.stackOf(primary[1+i]);
            if(group<0)return false;
            for(int member:s.stacks[group].members)if(s.wideAt(member)!=expected[i])return false;
            for(int option=0;option<2;++option){
                const auto w=app.control(widthChoice+2*i+option);
                if(app.send(w,BM_GETCHECK)!=(expected[i]==bool(option)?BST_CHECKED:BST_UNCHECKED))return false;
            }
        }
        for(int i=0;i<int(std::size(cards));++i){
            HWND w=app.window(cardClass,cards[i]);
            if(!s.slot(i).visible){if(w)return false;continue;}
            RECT r{};
            if(!w||!GetWindowRect(w,&r))return false;
            const int width=r.right-r.left,height=r.bottom-r.top;
            if(height<=0||(s.wideAt(i)?2*width<3*height:width!=height))return false;
        }
        return true;
    });
}

using Events=std::vector<widgets::SpecialDate>;
void verifyDates(const Child& app,const fs::path& dir,const Events& expected) {
    app.until("calendar events match list and disk without changing the task",[&]{
        widgets::State s;
        return widgets::loadState(dir,s)&&s.dates==expected&&
               s.tasks.size()==1&&s.tasks.front().text==task&&s.tasks.front().done&&
               app.send(app.visibleControl(dateList),LB_GETCOUNT)==LRESULT(expected.size());
    });
}

Events exerciseDates(const Child& app,const fs::path& dir,bool shots) {
    app.pane(dates);
    const HWND edit=app.control(dateTitle);
    auto title=[&](PCWSTR value){
        check(app.send(edit,WM_SETTEXT,0,LPARAM(value))!=0,"enter Chinese event title");
    };
    auto select=[&](int row){
        HWND list=app.control(dateList);
        check(app.send(list,LB_SETCURSEL,row)==row,"select calendar event");
        app.send(app.window(settingsClass),WM_COMMAND,MAKEWPARAM(dateList,LBN_SELCHANGE),LPARAM(list));
    };
    check(app.send(edit,EM_GETLIMITTEXT)==widgets::maxDateTitle,"calendar title length limit");
    app.click(datePrevious);
    app.click(dateNext);
    app.click(dateToday);
    SYSTEMTIME now{};
    GetLocalTime(&now);
    {
        using namespace std::chrono;
        const auto lead=weekday{sys_days{year{now.wYear}/unsigned(now.wMonth)/1}}.iso_encoding()-1;
        const auto grid=app.control(dateGrid);
        RECT bounds{};
        check(GetClientRect(grid,&bounds),"date grid bounds");
        const int x=MulDiv(17+34*lead,bounds.right,238),y=MulDiv(38,bounds.bottom,198);
        app.send(grid,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));
        app.send(grid,WM_LBUTTONUP,0,MAKELPARAM(x,y));
        wchar_t selected[80]{};
        app.send(grid,WM_GETTEXT,std::size(selected),LPARAM(selected));
        check(std::wstring(selected).ends_with(L"月 1 日"),"date grid mouse hit");
        app.click(dateToday);
    }
    const widgets::SpecialDate first{now.wYear,now.wMonth,now.wDay,L"相识纪念日"};
    title(L"　 ");
    check(!IsWindowEnabled(app.visibleControl(dateSave)),"blank event title accepted");
    title(first.title.c_str());
    const auto searchField=app.control(search);
    check(app.send(searchField,WM_SETTEXT,0,LPARAM(L"事件"))!=0,"start search during date edit");
    app.key(search,VK_ESCAPE);
    app.until("Escape in search preserves date draft",[&]{
        wchar_t text[widgets::maxDateTitle+1]{};
        return app.send(searchField,WM_GETTEXTLENGTH)==0&&
            app.send(edit,WM_GETTEXT,std::size(text),LPARAM(text))>0&&first.title==text;
    });
    app.click(dateSave);
    verifyDates(app,dir,{first});
    title(first.title.c_str());
    check(!IsWindowEnabled(app.visibleControl(dateSave)),"duplicate event accepted");
    using namespace std::chrono;
    const year_month_day tomorrow{sys_days{year{first.year}/first.month/first.day}+days{1}};
    widgets::SpecialDate second{int(tomorrow.year()),int(unsigned(tomorrow.month())),
                                int(unsigned(tomorrow.day())),L"旅行出发日"};
    app.send(app.control(dateGrid),WM_KEYDOWN,VK_RIGHT,1);
    title(second.title.c_str());
    app.click(dateSave);
    verifyDates(app,dir,{first,second});
    select(1);
    app.click(dateEdit);
    wchar_t text[widgets::maxDateTitle+1]{};
    app.send(edit,WM_GETTEXT,std::size(text),LPARAM(text));
    check(second.title==text,"title loaded for editing");
    title(L"取消修改");
    app.click(dateCancel);
    verifyDates(app,dir,{first,second});
    select(1);
    app.click(dateEdit);
    second.title=L"家人生日";
    title(second.title.c_str());
    app.click(dateSave);
    verifyDates(app,dir,{first,second});
    if(shots)corners(app,dir/L"dates.png");
    select(1);
    app.click(dateRemove);
    verifyDates(app,dir,{first,second});
    app.click(dateRemove);
    verifyDates(app,dir,{first});
    note("PASS special dates, keyboard day selection, edit, cancel, two-step deletion and independent tasks");
    return {first};
}

void exercise(const fs::path& exe, const fs::path& dir, bool shots) {
    wchar_t system[MAX_PATH]{};
    UINT n = GetSystemDirectoryW(system, MAX_PATH);
    check(n && n < MAX_PATH, "system directory");
    // These are real icon sources only. No application is launched by the test Dock.
    dock::Config seed;
    seed.x = .25;
    seed.y = .75;
    seed.paths = {exe.wstring(), (fs::path(system) / L"notepad.exe").wstring(),
                  (fs::path(system) / L"calc.exe").wstring(), (fs::path(system) / L"cmd.exe").wstring()};
    widgets::State initial;
    initial.tasks.push_back({task, true});
    check(dock::save(dir.wstring(), seed) && widgets::saveState(dir, initial), "seed private settings");
    Child app(exe, dir);
    app.ready();
    app.verifyPage(widgetsPage);
    check(app.send(app.control(general),BM_GETCHECK)==BST_CHECKED,"general widgets should open first");
    HWND original = app.window(settingsClass);
    check(app.send(original,WM_GETICON,ICON_SMALL)!=0,"missing settings icon at monitor DPI");
    note("PASS settings window has a small icon");
    if(shots){
        app.navigate(appearancePage);
        app.click(lightTheme);
        app.navigate(widgetsPage);
    }
    corners(app,shots?dir/L"widgets.png":fs::path{});
    app.click(zoom);
    corners(app,shots?dir/L"zoom.png":fs::path{});
    app.click(zoom);
    corners(app);
    app.navigate(appearancePage);
    if(shots)app.click(1230);
    Child(exe, dir).exited();
    app.ready();
    check(app.window(settingsClass) == original, "second --settings reused open window");
    app.closeSettings();
    Child(exe, dir).exited();
    app.ready();
    app.verifyPage(appearancePage);
    app.closeSettings();
    app.openFromTray();
    app.verifyPage(appearancePage);
    note("PASS first launch opens widgets, --settings and tray keep the most recently used section");
    check(PostMessageW(app.window(settingsClass),WM_KEYDOWN,VK_ESCAPE,0)!=FALSE,"send Escape");
    app.until("Escape closes settings",[&]{return !app.window(settingsClass);});
    app.send(app.dockWindow(),WM_COMMAND,100);
    app.ready();
    app.click(done);
    app.until("Done closes settings",[&]{return !app.window(settingsClass);});
    app.send(app.dockWindow(),WM_COMMAND,100);
    app.ready();
    note("PASS Escape and Done close only the settings window");
    for (int page : {dockPage, pinsPage, widgetsPage, appearancePage}) app.navigate(page, true);
    note("PASS Enter on each navigation button, page visibility and persistent actions");

    auto expectDock = [&](const char* what, auto valid) {
        app.until(what, [&] {
            dock::Config c;
            return dock::load(dir.wstring(), c) && valid(c);
        });
        note(std::string("PASS ") + what);
    };
    app.verifyMode(0);
    for (int mode : {1, 0, 2}) {
        app.click(wallpaperMode + mode);
        app.verifyMode(mode);
        expectDock("selected wallpaper mode persisted", [&](const auto& c) {
            return c.wallpaperMode == mode && c.paths == seed.paths;
        });
    }
    app.slider(glass,0,100,100);
    app.setByKey(glass,VK_HOME,0);
    expectDock("clear glass anchor",[](const dock::Config& c){return c.glassPercent()==0;});
    app.setGlass(50);
    expectDock("balanced glass anchor",[](const dock::Config& c){return c.glassPercent()==50;});
    {
        // A fully covered Dock suspends presentation. Use the normal reveal
        // action on this test process before inspecting its rendered frames.
        app.send(app.dockWindow(),WM_APP+51);
        const auto bar=app.control(glass);
        RECT track{},panel{};
        check(GetClientRect(bar,&track)&&GetClientRect(app.window(settingsClass),&panel),"track bounds");
        const int pad=MulDiv(16,panel.right,836);
        auto at=[&](int level){return MAKELPARAM(pad+MulDiv(track.right-2*pad,level,100),track.bottom/2);};
        app.send(bar,WM_LBUTTONDOWN,MK_LBUTTON,at(50));
        app.send(bar,WM_MOUSEMOVE,MK_LBUTTON,at(72));
        Sleep(180);
        note("72% drag preview: thumb="+std::to_string(app.position(glass))+
             " Dock="+std::to_string(INT_PTR(GetPropW(app.dockWindow(),L"GlassPercent"))-1)+
             " clock="+std::to_string(INT_PTR(GetPropW(app.window(cardClass,cards[0]),L"GlassPercent"))-1));
        app.until("uncommitted glass preview",[&]{
            return INT_PTR(GetPropW(app.dockWindow(),L"GlassPercent"))==73;
        });
        dock::Config saved;
        check(dock::load(dir.wstring(),saved)&&saved.glassPercent()==50,"preview wrote uncommitted setting");
        app.send(bar,WM_CANCELMODE);
        app.until("cancelled preview returns to 50",[&]{
            return app.position(glass)==50&&INT_PTR(GetPropW(app.dockWindow(),L"GlassPercent"))==51;
        });
        note("PASS drag previews glass without writing and cancellation restores the committed value");
    }
    app.setGlass(37);
    expectDock("37 percent glass persisted on Dock and visible groups",[&](const dock::Config& c){
        if(c.glassPercent()!=37||INT_PTR(GetPropW(app.dockWindow(),L"GlassPercent"))!=38)return false;
        for(int index:{0,1,3,4}){
            HWND w=app.window(cardClass,cards[index]);
            if(!w||INT_PTR(GetPropW(w,L"GlassPercent"))!=38)return false;
        }
        return true;
    });
    app.click(lightTheme);
    app.click(purple);
    app.verifyColors();
    expectDock("light theme and purple accent saved", [](const dock::Config& c) {
        return c.theme == 1 && c.accent == 1;
    });
    app.verifyPage(appearancePage);
    if(shots)corners(app,dir/L"material.png");
    app.setByKey(glass,VK_END,100);
    expectDock("thick glass anchor",[](const dock::Config& c){return c.glassPercent()==100;});
    app.pressClock();
    app.searchAndHistory();
    app.slider(dockScale, 70, 140, 100);
    app.click(5);
    auto standardBottom = [](const dock::Config& c) {
        return (c.iconScale == 100 || (!c.iconScale && c.size == 1)) && c.x == .5 && c.y == 1;
    };
    expectDock("Dock preview starts at bottom center, standard size", standardBottom);
    Sleep(150);
    app.dragDock(true);
    Sleep(150);
    dock::Config cancelled;
    check(app.send(app.control(5), BM_GETCHECK) == BST_CHECKED &&
          dock::load(dir.wstring(), cancelled) && standardBottom(cancelled) &&
          cancelled.paths == seed.paths, "cancelled preview drag changed position or pins");
    note("PASS cancelling Dock preview drag kept bottom center and pin order");
    app.dragDock(false);
    expectDock("Dock preview drag saved top center", [&](const dock::Config& c) {
        return app.position(dockScale) == 100 && c.x == .5 && c.y == 0 && c.paths == seed.paths;
    });
    check(app.send(app.control(30), BM_GETCHECK) == BST_CHECKED, "preview drag selects top placement");
    const int clicked = app.clickScale();
    expectDock("track click persisted", [&](const auto& c) { return c.iconScale == clicked; });
    check(app.dragScale(true) == clicked, "cancel restores last committed icon scale");
    Sleep(150);
    check(dock::load(dir.wstring(), cancelled) && cancelled.iconScale == clicked,
          "cancelled scale leaked into settings");
    const int dragged = app.dragScale(false);
    expectDock("track drag committed after cancellation", [&](const auto& c) { return c.iconScale == dragged; });
    app.setByKey(dockScale, VK_HOME, 70);
    app.key(dockScale, VK_RIGHT);
    app.until("Right increases icon scale", [&] { return app.position(dockScale) > 70; });
    app.setByKey(dockScale, VK_LEFT, 70);
    app.setByKey(dockScale, VK_END, 140);
    note("PASS Dock trackbar click, drag, cancellation, Home, Right, Left and End");
    app.click(5);
    auto appearance = [](const dock::Config& c) {
        return c.theme == 1 && c.accent == 1 && !c.hidden &&
               c.wallpaperMode == 2 && c.glassPercent() == 100 && c.iconScale == 140 &&
               c.x == .5 && c.y == 1 && c.monitor.empty();
    };
    expectDock("material, 140 percent icon scale and bottom-center placement", appearance);
    app.pins(4);
    auto paths = seed.paths;
    app.select({0,2});
    app.navigate(widgetsPage);
    app.pins(4);
    check(app.send(app.control(listId), LB_GETSELCOUNT) == 2 &&
          app.send(app.control(listId), LB_GETSEL, 0) == 1 &&
          app.send(app.control(listId), LB_GETSEL, 2) == 1, "multi-selection lost across pages");
    note("PASS nonadjacent pin selection retained across page switches");
    app.click(down);
    std::swap(paths[0],paths[1]);
    std::swap(paths[2],paths[3]);
    expectDock("move two nonadjacent rows down", [&](const auto& c){return c.paths==paths;});
    app.click(up);
    paths=seed.paths;
    expectDock("move same selection back up", [&](const auto& c){return c.paths==paths;});
    app.select({2});
    app.click(up);
    std::swap(paths[1], paths[2]);
    expectDock("move up", [&](const auto& c) { return c.paths == paths; });
    app.select({2});
    app.click(down);
    std::swap(paths[2], paths[3]);
    expectDock("move down", [&](const auto& c) { return c.paths == paths; });
    app.select({0, 2});
    app.click(unpin);
    paths = {seed.paths[2], seed.paths[1]};
    expectDock("unpin two nonadjacent rows, preserve order and preferences",
               [&](const auto& c) { return c.paths == paths && appearance(c); });
    app.pins(2);
    check(fs::is_regular_file(exe) && fs::is_regular_file(seed.paths[3]), "pins leave files intact");

    auto visible = [&](const Child& child, unsigned mask,bool hidden=false) {
        widgets::State state;
        if (!widgets::loadState(dir, state)||state.stacks.size()!=4||state.extras.size()!=4||
            state.desktopHidden!=hidden)return false;
        std::array<bool,std::size(cards)> live{};
        for(int k=0;k<int(std::size(primary));++k){
            const int index=primary[k],g=state.stackOf(index);
            if((g<0)!=(index==4))return false;
            const int front=g<0?index:state.stacks[g].members[state.stacks[g].active];
            live.at(front)=(mask&(1u<<k))!=0;
        }
        for(int i=0;i<int(live.size());++i){
            const bool expected=live[i];
            if (state.slot(i).visible != expected ||
                (child.window(cardClass, cards[i]) != nullptr) != (expected&&!hidden)) return false;
        }
        return true;
    };
    app.navigate(dockPage);
    const HWND host = app.dockWindow();
    auto expectVisibility = [&](bool hidden) {
        app.until("saved visibility, actual Dock and active group pages", [&] {
            dock::Config c;
            return app.owns(host) && app.dockWindow() == host && (IsWindowVisible(host) != FALSE) == !hidden &&
                   dock::load(dir.wstring(), c) && c.hidden == hidden && visible(app, initialGroups);
        });
        app.verifyVisibility(hidden);
    };
    expectVisibility(false);
    app.click(hideDock);
    expectVisibility(true);
    app.closeSettings();
    check(!IsWindowVisible(host) && app.owns(host), "hidden host retained after closing panel");
    Child(exe, dir, false).exited();
    app.ready();
    app.verifyPage(dockPage);
    expectVisibility(true);
    note("PASS second launch without --settings opened restoration controls without revealing Dock");
    app.closeSettings();
    app.openFromTray();
    app.verifyPage(dockPage);
    expectVisibility(true);
    app.click(hideDock);
    expectVisibility(false);
    note("PASS hidden Dock restored through tray, fixed groups retained");
    app.navigate(widgetsPage);
    exerciseDetails(app,shots);
    app.pane(sizes);
    Widths expected={true,true,false};
    verifyWidths(app,dir,expected);
    for(int i=0;i<int(expected.size());++i){
        expected[i]=!expected[i];
        app.click(widthChoice+2*i+int(expected[i]));
        verifyWidths(app,dir,expected);
    }
    note("PASS shared group widths, square clocks and fixed wide player");
    if(shots)corners(app,dir/L"sizes.png");
    const auto events=exerciseDates(app,dir,shots);
    app.pane(general);
    auto checkTint=[&](const Child& owner,int index) {
        owner.until("task color persisted and selected", [&] {
            widgets::State s;
            if(!widgets::loadState(dir,s)||s.taskTint!=index)return false;
            for(int i=0;i<widgets::taskTintCount;++i)
                if(owner.send(owner.control(taskTint+i),BM_GETCHECK)!=(i==index?BST_CHECKED:BST_UNCHECKED))return false;
            return true;
        });
    };
    app.click(detailRow+1);
    checkTint(app,0);
    app.click(taskTint+2);
    checkTint(app,2);
    app.key(taskTint+2,VK_LEFT);
    checkTint(app,1);
    note("PASS task color follows text by default and selects blue then green by click and keyboard");
    app.click(detailShown);
    app.until("hide agenda before adding from settings",[&]{return visible(app,initialGroups&~agendaBit);});
    app.click(detailAction);
    HWND input{};
    app.until("settings opens an inline editor on the restored card",[&]{
        HWND tasks=app.window(cardClass,L"LumaWidgets.Tasks");
        input=tasks?GetDlgItem(tasks,100):nullptr;
        return visible(app,initialGroups)&&app.owns(input)&&IsWindowVisible(input)&&GetPropW(tasks,L"TaskEntryLength");
    });
    check(!app.window(L"#32770"),"unexpected task dialog from settings");
    app.send(input,WM_CHAR,L'试',1);
    app.send(input,WM_KEYDOWN,VK_ESCAPE,1);
    app.until("cancel inline editor and retain settings",[&]{
        return !app.owns(input)&&app.window(settingsClass);
    });
    note("PASS settings restores a hidden reminder card for inline input and allows cancel");
    if(const auto reminder=app.window(cardClass,cards[2])){
        check(!IsWindowVisible(GetDlgItem(app.window(settingsClass),1112)),
              "calendar shortcut visible while the reminder page is on top");
        app.send(reminder,WM_MOUSEWHEEL,MAKEWPARAM(0,WHEEL_DELTA),0);
    }
    app.until("calendar returns to front", [&]{return app.window(cardClass,cards[1])&&!app.window(cardClass,cards[2]);});
    app.click(1112);
    app.click(detailBack);
    app.click(239);
    app.until("enable both device pages via one switch", [&]{return visible(app,allGroups);});
    app.click(204);
    app.until("temporarily hide all groups including weather",[&]{return visible(app,allGroups,true);});
    app.click(detailRow+2);
    check(!IsWindowEnabled(app.visibleControl(detailAction)),"hidden weather detail still accepts city input");
    app.click(detailBack);
    app.click(204);
    app.click(detailRow+2);
    app.until("restore weather and enable city input",[&]{return visible(app,allGroups)&&IsWindowEnabled(app.visibleControl(detailAction));});
    app.click(detailBack);
    note("PASS weather controls reflect temporary desktop visibility");
    app.click(208);
    app.until("hide weather individually", [&] { return visible(app,allGroups&~weatherBit); });
    app.click(204);
    app.until("temporarily hide only visible windows",[&]{return visible(app,allGroups&~weatherBit,true);});
    for(int id:{200,201,208,213,239})
        check(app.send(app.visibleControl(id),BM_GETCHECK)==(id==208?BST_UNCHECKED:BST_CHECKED),
              "temporary hide changed the group switch");
    app.click(204);
    app.until("restore without resurrecting hidden weather",[&]{return visible(app,allGroups&~weatherBit);});
    note("PASS temporary hiding preserves every group preference and restores the same cards");
    app.click(213);
    app.until("hide music while weather stays hidden", [&] { return visible(app, clockBit|agendaBit|devicesBit); });
    app.click(201);
    app.until("hide agenda", [&] { return visible(app, clockBit|devicesBit); });
    note("PASS fixed group visibility, disk and actual windows agree");
    app.click(detailRow);app.click(detailClock+1);app.click(detailBack);
    app.click(206);
    app.click(301);
    app.slider(widgetScale, 75, 130, 100);
    app.setByKey(widgetScale, VK_END, 130);
    app.until("130 percent widget scale persisted", [&] {
        widgets::State s;
        return widgets::loadState(dir, s) && s.zoom == 130;
    });
    app.setByKey(widgetScale, VK_HOME, 75);
    auto preferences = [&](bool digital) {
        widgets::State s;
        return widgets::loadState(dir,s)&&s.stackOf(0)>=0&&s.locked&&s.slot(7).visible==digital&&
               s.slot(0).visible!=digital&&s.zoom==75&&
               s.inkMode == 1 && s.city.empty() && !s.musicOnline && s.tasks.size() == 1 &&
               s.tasks[0].text == task && s.tasks[0].done;
    };
    app.until("widget preferences", [&] { return preferences(true); });
    note("PASS clock mode, lock, ink, 75 to 130 percent widget scale and retained task");
    app.navigate(appearancePage);
    app.verifyMode(2);
    app.slider(glass,0,100,100);
    app.setGlass(37);
    expectDock("non-preset glass before restart",[](const dock::Config& c){return c.glassPercent()==37;});
    app.navigate(dockPage);
    app.slider(dockScale, 70, 140, 140);
    check(app.send(app.control(5), BM_GETCHECK) == BST_CHECKED, "placement across pages");
    note("PASS page navigation via BM_CLICK and retained appearance and Dock selections");
    app.send(app.dockWindow(), WM_CLOSE);
    app.exited();

    Child restarted(exe, dir);
    restarted.ready();
    restarted.verifyPage(widgetsPage);
    restarted.navigate(appearancePage);
    restarted.verifyMode(2);
    restarted.verifyColors();
    restarted.slider(glass,0,100,37);
    dock::Config intermediate;
    check(dock::load(dir.wstring(),intermediate)&&intermediate.glassPercent()==37,
          "non-preset glass after restart");
    note("PASS non-preset glass retained after restart");
    restarted.setByKey(glass,VK_END,100);
    dock::Config restored;
    restarted.until("appearance on restart",[&]{return dock::load(dir.wstring(),restored)&&appearance(restored);});
    restarted.navigate(dockPage);
    restarted.slider(dockScale, 70, 140, 140);
    restarted.verifyVisibility(false);
    note("PASS restored static wallpaper, theme, accent, visibility and icon scale");
    restarted.until("visibility after restart", [&] { return visible(restarted, clockBit|devicesBit); });
    // Force a fresh write from both live models to verify they actually read the files.
    restarted.navigate(widgetsPage);
    restarted.pane(sizes);
    verifyWidths(restarted,dir,expected);
    restarted.pane(dates);
    verifyDates(restarted,dir,events);
    restarted.pane(general);
    note("PASS custom widths and separate calendar events retained after restart");
    restarted.click(detailRow+1);
    checkTint(restarted,1);
    restarted.click(taskTint);
    checkTint(restarted,0);
    note("PASS task color retained on restart and reset to follow text");
    restarted.click(detailBack);
    restarted.slider(widgetScale, 75, 130, 75);
    restarted.click(detailRow);restarted.click(detailClock);restarted.click(detailBack);
    restarted.until("retained widget settings", [&] { return preferences(false); });
    restarted.pins(2);
    restarted.select({0});
    restarted.click(down);
    std::swap(paths[0], paths[1]);
    restarted.until("retained Dock settings and pin order", [&] {
        dock::Config c;
        return dock::load(dir.wstring(), c) && c.paths == paths && appearance(c);
    });
    restarted.navigate(widgetsPage);
    restarted.pane(general);
    exerciseStackVisibility(restarted);
    exerciseLibrary(restarted,dir,shots);
    exerciseClockTimer(restarted,shots);
    restarted.send(restarted.dockWindow(), WM_CLOSE);
    restarted.exited();
    note("PASS restart retained both configurations and order, clean shutdown");
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        const bool shots=argc==4&&!wcscmp(argv[3],L"--capture");
        const bool library=argc==4&&!wcscmp(argv[3],L"--library");
        check(argc == 3||shots||library, "usage: settings_probe.exe path/to/LumaTiles.exe new-directory [--capture|--library]");
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        const auto exe = fs::absolute(argv[1]).lexically_normal();
        auto dir = fs::absolute(argv[2]).lexically_normal();
        if (dir.filename().empty()) dir = dir.parent_path();
        check(fs::is_regular_file(exe), "missing executable");
        check(fs::create_directories(dir), "refusing to reuse an existing test directory");
        logFile.open(dir / L"settings-probe.log");
        check(logFile.good(), "open probe log");
        if(library)libraryOnly(exe,dir);
        else exercise(exe, dir, shots);
        return 0;
    } catch (const winrt::hresult_error& e) {
        note("FAIL WGC "+winrt::to_string(e.message()));
        return 1;
    } catch (const std::exception& e) {
        note(std::string("FAIL ") + e.what());
        return 1;
    }
}

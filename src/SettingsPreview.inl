// A second swap chain, sharing the desktop renderer's D3D device. No screen
// capture or GPU readback. Hidden cards use the model's inactive content.
void SettingsWindow::refreshPreview(){
    if(!ready||IsIconic(hwnd))return;
    if(page==Look)InvalidateRect(child(ClockPreview),nullptr,FALSE);
    else if(page==Widgets&&detail>=0)InvalidateRect(child(TilePreview),nullptr,FALSE);
}

// Let the live card drive preview changes. There is no second poller for
// music, CPU, photos or the weather, and an obscured panel stays dormant.
void SettingsWindow::cardPresented(int index){
    if(!ready||!live.host||index!=activeIndex(page==Look?0:detail))return;
    if(IsIconic(hwnd)||GetForegroundWindow()!=hwnd||live.comparing||clockDown)return;
    const auto now=GetTickCount64();
    const auto& card=app.desk.cards[index];
    if(now-live.lastFrame<125&&(card.moving||card.climate.sky!=widgets::Sky::None||
                              card.view.kind==widgets::Kind::Music))return;
    refreshPreview();
}

void SettingsWindow::alignPreview(){
    const bool showing=page==Widgets&&detail>=0;
    auto host=showing?child(TilePreview):page==Look?child(ClockPreview):nullptr;
    const int kind=showing?detailKind():page==Look?-2:-1;
    if(live.host!=host||live.kind!=kind){
        if(live.comparing)comparePreview(false);
        if(live.host!=host){live.renderer.reset();live.extent={};}
        live.host=host;
        live.kind=kind;
        if(page==Look)live.material=app.config.glassPercent();
        if(showing){
            const auto& s=app.desk.state;
            live.material=s.tileGlass[kind]<0?app.config.glassPercent():s.tileGlass[kind];
            live.ink=s.tileInk[kind]<0?s.inkMode:s.tileInk[kind];
            live.musicCover=s.musicCover;
        }
        scheduleClock();
    }
    if(!host)return;
    const int extra=detailShift();
    if(showing){
        for(const auto& c:controls){
            const int id=GetDlgCtrlID(c.hwnd);
            if(id!=TilePreview&&id!=DetailVisible&&id!=DetailStack)continue;
            const RECT target=rect(c.x,c.y+(id==TilePreview?0:extra),c.w,c.h+(id==TilePreview?extra:0));
            RECT current{};GetWindowRect(c.hwnd,&current);
            MapWindowPoints(nullptr,hwnd,reinterpret_cast<POINT*>(&current),2);
            if(!EqualRect(&current,&target))MoveWindow(c.hwnd,target.left,target.top,
                target.right-target.left,target.bottom-target.top,FALSE);
        }
    }
    RECT bounds{};GetClientRect(host,&bounds);
    if(live.extent.cx==bounds.right&&live.extent.cy==bounds.bottom)return;
    live.extent={bounds.right,bounds.bottom};
    const int diameter=px(2*(showing?groupRadius:itemRadius));
    HRGN clip=CreateRoundRectRgn(0,0,bounds.right+1,bounds.bottom+1,diameter,diameter);
    if(clip&&!SetWindowRgn(host,clip,FALSE))DeleteObject(clip);
}

void SettingsWindow::comparePreview(bool original){
    if(original==live.comparing)return;
    live.comparing=original;
    const auto held=GetCapture();
    if(!original&&(held==child(Compare)||held==child(TilePreview)))ReleaseCapture();
    caption(child(Compare),original?L"调整前":L"按住对比");
    InvalidateRect(child(Compare),nullptr,FALSE);
    refreshPreview();
}

bool SettingsWindow::drawLivePreview(HWND control,RECT bounds){
    const bool global=GetDlgCtrlID(control)==ClockPreview;
    if(!ready||live.host!=control||app.blocked()||IsIconic(hwnd)||!app.gpu)return false;
    const int w=bounds.right,h=bounds.bottom;
    if(w<=0||h<=0)return false;
    auto& d=app.desk;
    const auto& s=d.state;
    const int index=activeIndex(global?0:detail);
    const int kind=global?0:detailKind();
    const bool present=index>=0&&index<int(d.cards.size())&&d.cards[index].id==kind;
    const auto* card=present?&d.cards[index]:nullptr;
    auto v=card?card->view:widgets::View{};
    v.kind=widgets::Kind(kind);
    v.wideCard=s.isWide(v.kind);
    v.editing=false;
    v.focus=v.hovered=v.pressed=widgets::None;
    v.contrast=contrast;
    if(v.kind==widgets::Kind::Music){
        // Comparing uses the layout on entry, even when the player is
        // paused or the desktop card is hidden and has no render frames.
        v.detail.open=live.comparing?live.musicCover:s.musicCover;
        v.detail.phase=v.detail.open?1.f:0.f;
    }
    if(v.kind==widgets::Kind::Clock&&index>=0){
        v.digital=s.digitalAt(index);
        v.countdown=s.countdownAt(index);
    }
    if(!card&&v.kind==widgets::Kind::Note)v.entry.text=d.personal.note;
    if(v.kind==widgets::Kind::Photos&&!v.personal.photo&&v.personal.status.empty()&&!d.personal.folder.empty())
        v.personal.status=L"已选择相册";
    GetLocalTime(&v.now);
    auto glassStyle=app.settings;
    int ink=s.inkMode;
    if(global&&clockDown)glassStyle.applyGlassPercent(live.material);
    if(!global){
        glassStyle.applyGlassPercent(live.comparing?live.material:scaleOf(TileMaterial));
        ink=live.comparing?live.ink:s.tileInk[kind]<0?s.inkMode:s.tileInk[kind];
    }
    try{
        if(!live.renderer)live.renderer=std::make_shared<luma::Renderer>(control,false,app.gpu.get());
        const auto renderer=live.renderer;
        renderer->resize(w,h);
        if(renderer!=live.renderer)return false;
        app.syncWallpaper();
        auto* bg=&app.background;
        if(card&&card->monitor&&card->monitor!=app.monitor){
            const auto other=d.backgrounds.find(card->monitor);
            if(other!=d.backgrounds.end()&&other->second)bg=other->second.get();
        }
        auto* texture=app.opaque||bg->live()?nullptr:bg->view();
        const float tileWidth=float(v.wideCard?widgets::wide:widgets::side);
        const luma::Shape shape{tileWidth,float(widgets::side),27,true};
        luma::Pose pose;
        pose.x=w*.5f;pose.y=h*.5f;
        pose.scale=std::min((h-2*px(global?9:13))/shape.height,(w-2*px(12))/shape.width);
        if(pose.scale<=0)return false;
        pose.motion.force.x=global?force.x:0;
        pose.dx=global?float(touch.x):0;
        pose.dy=global?float(touch.y):0;
        if(global)preview.lens={0,0,w,h};

        // Reproject around the actual physical card centre. The material
        // samples the same wallpaper region even on a differently scaled UI.
        auto source=bg->bounds();
        const bool located=card&&card->monitor&&
            (card->monitor==app.monitor||bg!=&app.background);
        const float desktopScale=located?std::max(.01f,card->layout.scale):dpi/96.f;
        const int mx=(source.left+source.right)/2,my=(source.top+source.bottom)/2;
        const int rx=int(std::lround(tileWidth*desktopScale*.5f));
        const int ry=int(std::lround(shape.height*desktopScale*.5f));
        const RECT actual=located?card->layout.rect(card->pos):RECT{mx-rx,my-ry,mx+rx,my+ry};
        if(texture){
            const double zoom=pose.scale/desktopScale;
            auto map=[](LONG edge,LONG a,LONG b,int span,double factor){
                return LONG(std::lround((edge-.5*(a+b))*factor+.5*span));
            };
            source={map(source.left,actual.left,actual.right,w,zoom),map(source.top,actual.top,actual.bottom,h,zoom),
                    map(source.right,actual.left,actual.right,w,zoom),map(source.bottom,actual.top,actual.bottom,h,zoom)};
        }
        v.light=texture&&(ink?ink==1:bg->lightBehind(actual,v.light));
        auto frame=pose.snapshot(glassStyle,w,h,source,true,!texture,shape);
        if(texture){
            frame.scene=-1.f;
            frame.inkTone=v.contrast?0.f:v.light?-1.f:1.f;
            if(card&&card->climate.sky!=widgets::Sky::None){
                const auto now=GetTickCount64();
                frame.rainTime=float((now-d.weatherEpoch)%86400000)/1000.f;
                frame.rainAmount=card->climate.rain();
                frame.rainSeed=float(index);
                frame.weatherKind=float(int(card->climate.sky));
                frame.weatherStrength=card->climate.strength;
                widgets::weatherLight(frame,v.weather,now);
            }
        }
        v.hover=0;v.pressure=frame.pressure;
        renderer->draw(frame,shape,texture);
        widgets::paint(*renderer,s,v,frame.w/shape.width,frame.cx,frame.cy);
        renderer->present();
        live.lastFrame=GetTickCount64();
        if(d.test&&live.host==control){
            SetPropW(control,L"GlassPressure",HANDLE(INT_PTR(std::lround(pose.motion.force.x*100.f))));
            SetPropW(control,L"PreviewKind",HANDLE(INT_PTR(kind+1)));
            SetPropW(control,L"MusicCoverMode",HANDLE(INT_PTR(v.kind==widgets::Kind::Music&&v.detail.open)));
            SetPropW(control,L"PreviewMaterial",HANDLE(INT_PTR(glassStyle.glassPercent()+1)));
            SetPropW(control,L"PreviewInk",HANDLE(INT_PTR(ink+1)));
            SetPropW(control,L"PreviewFrame",HANDLE(INT_PTR(renderer->frames)));
            SetPropW(control,L"PreviewWallpaper",HANDLE(INT_PTR(texture?1:2)));
        }
        return true;
    }catch(...){
        live.renderer.reset();
        return false;
    }
}

// The library never reads a desktop or a user's messages and media. Each
// sample uses a local scene, the shared optical material and its own ink.
void thumbnail(HDC dc,RECT bounds,Kind kind,bool large,bool alternate=false){
    const int i=int(kind);
    const int h=dip(46),w=large?dip(96):h;
    int left=(bounds.left+bounds.right-w)/2,top=(bounds.top+bounds.bottom-h)/2;
    RECT rect{left,top,left+w,top+h};
    auto& pixels=samples[int(large)][i];
    if(!app.opaque&&!contrast&&pixels.empty()&&!app.cards.empty()&&app.cards[0].gpu){
        auto& shared=app.cards[0].gpu;
        if(!glass||graphicsDevice!=shared->device()){
            glass=std::make_unique<dock::ControlGlass>(shared.get());
            graphicsDevice=shared->device();
        }
        const int pad=std::max(3,dip(6)),sw=w+2*pad,sh=h+2*pad;
        // Use a different crop of the same built-in illustration for each
        // row. Only cached local thumbnails survive past this frame.
        auto image=dock::settingsArt(sw*2,sh*2,true);
        constexpr int crop[kindCount][2]={{70,90},{10,20},{85,57},{15,88},{100,25},{55,96},{2,53}};
        std::vector<uint32_t> tile(size_t(sw)*sh);
        for(int row=0;row<sh;++row){
            const auto from=image.data()+(sh*crop[i][1]/100+row)*2*sw+sw*crop[i][0]/100;
            std::copy_n(from,sw,tile.data()+row*sw);
        }
        std::vector<uint32_t> rendered;
        if(glass->render(tile,sw,sh,{pad,pad,w+pad,h+pad},float(dip(8)),
                         app.glass,0.f,0.f,0.f,rendered)){
            pixels.resize(size_t(w)*h);
            for(int row=0;row<h;++row)
                std::copy_n(rendered.data()+(row+pad)*sw+pad,w,pixels.data()+row*w);
        }
    }
    if(!alternate){
        auto bevel=rect;
        InflateRect(&bevel,dip(1),dip(1));
        capsule(dc,bevel,dip(9),c.card);
    }
    gp::Graphics g(dc);
    g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
    gp::GraphicsPath frame;
    outline(frame,rect,float(dip(8)));
    if(!app.opaque&&!contrast&&pixels.size()==size_t(w)*h){
        gp::Bitmap image(w,h,w*4,PixelFormat32bppRGB,reinterpret_cast<BYTE*>(pixels.data()));
        gp::TextureBrush texture(&image,gp::WrapModeClamp);
        texture.TranslateTransform(float(rect.left),float(rect.top));
        g.FillPath(&texture,&frame);
    }else{
        gp::SolidBrush bg(rgb(contrast?c.ink:RGB(49,70,111)));
        g.FillPath(&bg,&frame);
    }
    g.TranslateTransform(float(rect.left),float(rect.top));
    g.ScaleTransform(w/(large?121.f:58.f),h/58.f);
    using Color=gp::Color;
    const auto ink=rgb(contrast?c.canvas:RGB(255,255,255));
    auto soft=ink;if(!contrast)soft=Color(189,255,255,255);
    const auto accent=contrast?ink:Color(255,195,77);
    auto dot=[&](float x,float y,float r,Color color){
        gp::SolidBrush brush(color);g.FillEllipse(&brush,x-r,y-r,r*2,r*2);
    };
    auto line=[&](float x,float y,float right,float bottom,float size,Color color){
        gp::Pen pen(color,size);pen.SetLineCap(gp::LineCapRound,gp::LineCapRound,gp::DashCapRound);
        g.DrawLine(&pen,x,y,right,bottom);
    };
    auto ring=[&](float x,float y,float r,float weight,Color color){
        gp::Pen pen(color,weight);g.DrawEllipse(&pen,x-r,y-r,2*r,2*r);
    };
    constexpr float pi=3.14159265f;
    switch(Kind(i)){
    case Kind::Clock:
        if(alternate){
            gp::Font font(L"Segoe UI",14.f,gp::FontStyleBold,gp::UnitPixel);
            gp::SolidBrush white(ink);
            g.SetTextRenderingHint(gp::TextRenderingHintAntiAliasGridFit);
            g.DrawString(L"9:41",-1,&font,gp::PointF(3,18),&white);
            break;
        }
        for(int t=0;t<60;++t){
            const auto a=t*pi/30;
            const float x=std::sin(a),y=std::cos(a),v=t%5?22.6f:20.f;
            line(29+v*x,29+v*y,29+24*x,29+24*y,t%5?.6f:1.45f,t%5?soft:ink);
        }
        line(29,29,17,22,2.7f,ink);line(29,29,43,18,2.f,ink);
        line(27,24,36,47,.9f,accent);dot(29,29,2,accent);
        break;
    case Kind::Calendar:{
        SYSTEMTIME now{};GetLocalTime(&now);
        const int day=now.wDay;
        const int startDay=(7+int(now.wDayOfWeek)-(day-1)%7)%7;
        line(8,9,20,9,3.7f,contrast?ink:Color(255,157,142));
        for(int n=0;n<31&&validDate(now.wYear,now.wMonth,n+1);++n){
            const int k=startDay+n;
            const float x=8.f+7.f*(k%7),y=17.f+6.5f*(k/7);
            dot(x,y,n+1==day?2.75f:1.13f,n+1==day?accent:soft);
        }
        if(large){
            for(int n=0;n<3;++n){
                float y=12.f+16*n;dot(65,y,1.8f,n==1?accent:ink);
                line(71,y,108.f-n*5,y,2.1f,ink);line(71,y+5,90.f+n*2,y+5,1.35f,soft);
            }
        }
        break;}
    case Kind::Tasks:
        line(9,10,27,10,3,ink);
        line(large?108.f:45.f,10,large?114.f:51.f,10,1.2f,ink);
        line(large?111.f:48.f,7,large?111.f:48.f,13,1.2f,ink);
        for(int n=0;n<3;++n){
            float y=22.f+11.5f*n;
            if(!n){line(7,y,10,y+2,1.45f,ink);line(10,y+2,14,y-3,1.45f,ink);}
            else ring(10,y,3,.97f,ink);
            const float end=(large?92.f:43.f)+(n==1?6.f:n==2?-8.f:0);
            line(19,y,end,y,2.3f,n?ink:soft);
        }
        break;
    case Kind::Weather:{
        const float x=large?17.f:27.f,y=large?17.f:20.f;
        dot(x+5,y-5,6,accent);
        if(alternate){
            for(int n=0;n<8;++n){
                const float a=n*pi/4.f,u=std::cos(a),v=std::sin(a);
                line(x+5+8*u,y-5+8*v,x+5+11*u,y-5+11*v,1.7f,accent);
            }
        }
        auto cloud=[&](float u,float v,float s){
            dot(u-6*s,v,4.7f*s,ink);dot(u,v-3*s,6.5f*s,ink);dot(u+6*s,v,4.7f*s,ink);
            line(u-5*s,v+1*s,u+5*s,v+s,7.2f*s,ink);
        };
        if(!alternate)cloud(x,y,1.f);
        if(large){
            line(34,12,51,12,3,ink);line(34,19,44,19,1.4f,soft);
            for(int n=0;n<6;++n){
                float u=12.f+n*19;
                if(n==1||n==3)dot(u,38,3.7f,accent);else cloud(u,38,.44f);
                line(u-3,48,u+3,48,1.7f,soft);
            }
        }
        gp::Font font(L"Segoe UI",large?22.f:20.f,gp::FontStyleRegular,gp::UnitPixel);
        gp::SolidBrush white(ink);
        g.SetTextRenderingHint(gp::TextRenderingHintAntiAliasGridFit);
        g.DrawString(alternate?L"28°":L"23°",-1,&font,large?gp::PointF(79,0):gp::PointF(11,25),&white);
        break;}
    case Kind::System:{
        // Keep preview data local and static. Opening the library must not
        // start CPU, memory or GPU polling for hidden desktop widgets.
        const float step=large?39.f:16.f;
        constexpr float levels[]{.32f,.72f,.49f};
        constexpr PCWSTR labelsForMeter[]={L"CPU",L"RAM",L"GPU"};
        gp::Font font(L"Segoe UI",large?8.5f:7.f,gp::FontStyleBold,gp::UnitPixel);
        gp::SolidBrush white(ink);
        g.SetTextRenderingHint(gp::TextRenderingHintAntiAliasGridFit);
        for(int n=0;n<3;++n){
            const float x=large?10.f+n*step:7.f;
            const float y=large?8.f:6.f+n*step;
            const auto tint=contrast?ink:n==0?Color(115,236,255):n==1?Color(185,244,176):accent;
            g.DrawString(labelsForMeter[n],-1,&font,gp::PointF(x-1,y),&white);
            if(large){
                constexpr float signal[]={.1f,.28f,.16f,.46f,.12f,.7f,.6f,.96f,.23f,.3f,.15f};
                for(int p=1;p<11;++p){
                    const float a=signal[(p-1+2*n)%11],b=signal[(p+2*n)%11];
                    line(x+2.6f*(p-1),38-16*a,x+2.6f*p,38-16*b,1.6f,tint);
                }
            }
            const float yBar=large?46.f:y+5.f,xBar=large?x:x+19.f;
            line(xBar,yBar,xBar+25,yBar,2.6f,soft);
            line(xBar,yBar,xBar+25*levels[n],yBar,2.6f,tint);
        }
        break;}
    case Kind::Battery:{
        const auto charge=contrast?ink:Color(112,250,170);
        const float x=large?(alternate?4.f:14.f):13.f,y=large?21.f:11.f;
        const float length=large&&alternate?22.f:31.f;
        gp::GraphicsPath shell;
        outline(shell,{LONG(x),LONG(y),LONG(x+length),LONG(y+17)},4);
        gp::Pen edge(ink,1.4f);g.DrawPath(&edge,&shell);
        line(x+length+1.5f,y+6,x+length+1.5f,y+10,1.8f,ink);
        gp::SolidBrush cell(charge);
        g.FillRectangle(&cell,x+2.4f,y+2.5f,(length-5.f)*.81f,11.f);
        gp::Font font(L"Segoe UI",large?19.f:16.f,gp::FontStyleBold,gp::UnitPixel);
        gp::SolidBrush white(ink);
        g.SetTextRenderingHint(gp::TextRenderingHintAntiAliasGridFit);
        g.DrawString(L"82%",-1,&font,large?gp::PointF(56,9):gp::PointF(10,29),&white);
        if(large){
            line(60,39,98,39,2.3f,ink);line(60,46,85,46,1.6f,soft);
        }
        break;}
    case Kind::Music:{
        gp::LinearGradientBrush cover(gp::PointF(10,6),gp::PointF(20,23),Color(255,179,110),Color(237,60,130));
        gp::GraphicsPath tile;
        outline(tile,{7,6,25,24},4);
        if(!contrast)g.FillPath(&cover,&tile);
        line(13,18,13,12,1.45f,ink);line(19,17,19,11,1.45f,ink);line(13,12,19,11,1.45f,ink);
        dot(12,18,1.7f,ink);dot(18,17,1.7f,ink);
        line(30,11,73,11,3,ink);line(30,18,52,18,1.6f,soft);
        constexpr float bars[]{3,5,1,4,2};
        for(int n=0;n<5;++n)line(99.f+n*3,14-bars[n],99.f+n*3,14+bars[n],1.6f,ink);
        line(8,30,99,30,2.7f,ink);line(8,36,64,36,1.7f,soft);
        line(8,47,55,47,1.5f,soft);line(8,47,24,47,1.5f,ink);
        dot(91,47,6,ink);
        gp::SolidBrush opposite(rgb(contrast?c.ink:RGB(39,49,76)));
        gp::PointF play[]={{89.5f,43.8f},{89.5f,50.2f},{94.f,47.f}};
        g.FillPolygon(&opposite,play,3);
        for(int d:{-1,1}){
            gp::SolidBrush white(ink);
            float px=91.f+16*d;
            gp::PointF next[]={{px-2*d,44},{px-2*d,50},{px+2*d,47}};
            g.FillPolygon(&white,next,3);line(px+2*d,44,px+2*d,50,1.1f,ink);
        }
        break;}
    }
}

void drawCatalog(HDC dc){
    capsule(dc,box(0,4,panelWidth,rowHeight*itemCount+2),dip(14),c.card,c.border);
    for(int i=0;i<itemCount;++i){
        const int top=5+i*rowHeight;
        const auto& item=catalog[i];
        if(i)solid(dc,{dip(149),dip(top),dip(539),dip(top)+1},c.border);
        const bool large=int(item.first)<int(app.cards.size())&&app.state.wideAt(int(item.first));
        const int width=large?96:46;
        const int shift=item.first==Kind::Music?0:large?25:34;
        const int x=(149-width-shift)/2;
        if(shift)thumbnail(dc,box(x,top+14,width,46),item.second,large,true);
        thumbnail(dc,box(x+shift,top+(shift?28:21),width,46),item.first,large);
        text(dc,box(149,top+20,330,23),bold,c.ink,item.name);
        if(i==weatherRow){
            paintedWeather=weatherTitle();
            text(dc,box(149,top+45,162,23),captionFont,c.secondary,paintedWeather);
        }else{
            text(dc,box(149,top+45,330,23),captionFont,c.secondary,item.detail);
        }
    }
}

void drawCatalogControl(HDC dc,RECT r,int id,bool active,bool hot,bool down,COLORREF base){
    if(isToggle(id)){
        const bool on=app.shown(int(catalog[id-ToggleGroup].first));
        const int w=dip(35),h=dip(20),x=(r.right-w)/2,y=(r.bottom-h)/2;
        const int inset=dip(2),d=h-2*inset,thumb=d+(down?dip(4):0);
        const auto off=contrast?c.card:dark?RGB(100,100,105):RGB(192,193,198);
        capsule(dc,{x,y,x+w,y+h},h/2,on?c.accent:off,contrast?c.ink:CLR_INVALID);
        const int left=on?x+w-inset-thumb:x+inset;
        capsule(dc,{left,y+inset,left+thumb,y+h-inset},d/2,
                contrast?(on?c.onAccent:c.ink):RGB(255,255,255));
        return;
    }
    const bool arrow=id==PagePrev||id==PageNext;
    const auto ink=!active&&!contrast?blend(base,c.ink,.34f):c.ink;
    auto fill=hot?c.hover:contrast?base:blend(base,c.ink,dark?.135f:.068f);
    if(down&&!contrast)fill=blend(fill,c.ink,.12f);
    auto b=r;
    InflateRect(&b,-dip(2),-dip(2));
    capsule(dc,b,(b.bottom-b.top)/2,fill,contrast?c.ink:CLR_INVALID);
    if(arrow){
        gp::Graphics g(dc);g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
        gp::Pen pen(rgb(ink),std::max(1.2f,1.6f*dpi/96.f));
        pen.SetLineCap(gp::LineCapRound,gp::LineCapRound,gp::DashCapRound);
        const float x=(r.right-1)*.5f,y=(r.bottom-1)*.5f;
        const float dy=4.5f*dpi/96.f,dx=dy*(id==PagePrev?-.5f:.5f);
        g.DrawLine(&pen,x-dx,y-dy,x+dx,y);g.DrawLine(&pen,x+dx,y,x-dx,y+dy);
    }else{
        const auto& city=app.state.cityAt(app.activeCard(weatherIndex));
        PCWSTR label=city.empty()?L"选择城市…":L"更换城市…";
        text(dc,r,body,ink,label,DT_CENTER);
    }
}

// Private to WidgetArt.cpp. All positions use the same local DIP coordinates
// for painting and input, even while the surrounding glass is depressed.
constexpr Box songLines{11,71,339,121}, waitingAction{103,89,337,127};
constexpr Box backKey{193,121,235,160}, playKey{241,121,285,160}, nextKey{291,121,333,160};

int musicHit(const luma::Track& song,float x,float y){
    if(inside(song.connected ? songLines : waitingAction,x,y))return MusicLyrics;
    if(!song.connected)return None;
    if(song.canPrev && inside(backKey,x,y))return MusicPrev;
    if(song.canToggle && inside(playKey,x,y))return MusicPlay;
    if(song.canNext && inside(nextKey,x,y))return MusicNext;
    return None;
}

// Decode at most once per thumbnail publication and D2D device, including
// malformed images. A failed decode always leaves the musical-note fallback.
struct AlbumArt {
    std::weak_ptr<const luma::Bytes> source;
    ComPtr<ID2D1Device> device;
    ComPtr<ID2D1BitmapBrush> image;
    void update(ID2D1DeviceContext* dc,const std::shared_ptr<const luma::Bytes>& bytes){
        if(!bytes){source.reset();device.Reset();image.Reset();return;}
        ComPtr<ID2D1Device> active;
        dc->GetDevice(&active);
        if(device.Get()==active.Get() && source.lock()==bytes)return;
        source=bytes;
        device=active;
        image.Reset();
        if(bytes->empty() || bytes->size()>8*1024*1024)return;
        ComPtr<IWICImagingFactory> wic;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        UINT w{},h{};
        if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&wic)))||
           FAILED(wic->CreateStream(&stream))||
           FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes->data()),DWORD(bytes->size())))||
           FAILED(wic->CreateDecoderFromStream(stream.Get(),nullptr,WICDecodeMetadataCacheOnDemand,&decoder))||
           FAILED(decoder->GetFrame(0,&frame))||FAILED(frame->GetSize(&w,&h))||
           !w||!h||w>8192||h>8192||uint64_t(w)*h>16777216)return;

        ComPtr<IWICBitmapClipper> crop;
        ComPtr<IWICBitmapScaler> scaler;
        ComPtr<IWICFormatConverter> pixels;
        const UINT edge=std::min(w,h),size=std::min(edge,224u);
        const WICRect square{INT((w-edge)/2),INT((h-edge)/2),INT(edge),INT(edge)};
        if(FAILED(wic->CreateBitmapClipper(&crop))||FAILED(crop->Initialize(frame.Get(),&square))||
           FAILED(wic->CreateBitmapScaler(&scaler))||
           FAILED(scaler->Initialize(crop.Get(),size,size,WICBitmapInterpolationModeFant))||
           FAILED(wic->CreateFormatConverter(&pixels))||
           FAILED(pixels->Initialize(scaler.Get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,
                                     nullptr,0,WICBitmapPaletteTypeCustom)))return;
        ComPtr<ID2D1Bitmap1> bitmap;
        const auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
        if(FAILED(dc->CreateBitmapFromWicBitmap(pixels.Get(),&props,&bitmap))||
           FAILED(dc->CreateBitmapBrush(bitmap.Get(),&image)))return;
        const float scale=48.f/size;
        image->SetTransform(D2D1::Matrix3x2F::Scale(scale,scale)*D2D1::Matrix3x2F::Translation(18,15));
    }
    void draw(Art& a){
        const auto& t=a.v.music.track;
        update(a.dc,t.connected?t.cover:nullptr);
        const float x=18,y=t.connected?15.f:46.f,s=t.connected?48.f:76.f;
        auto tile=RoundedRect(RectF(x,y,x+s,y+s),s*.21f,s*.21f);
        if(!a.v.contrast){
            auto shadow=tile;
            shadow.rect.top+=2;shadow.rect.bottom+=2;
            a.dc->FillRoundedRectangle(shadow,a.brush(ColorF(0x000000,.18f)));
        }
        if(image)a.dc->FillRoundedRectangle(tile,image.Get());
        else{
            if(a.v.contrast)a.dc->FillRoundedRectangle(tile,a.brush(a.ink));
            else{
                D2D1_GRADIENT_STOP stops[]={{0,ColorF(0xff836b)},{.58f,ColorF(0xfa365c)},{1,ColorF(0xcb1452)}};
                ComPtr<ID2D1GradientStopCollection> ramp;
                ComPtr<ID2D1LinearGradientBrush> gradient;
                check(a.dc->CreateGradientStopCollection(stops,3,&ramp));
                check(a.dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(
                    Point2F(x,y),Point2F(x+s*.42f,y+s)),ramp.Get(),&gradient));
                a.dc->FillRoundedRectangle(tile,gradient.Get());
            }
            auto note=a.v.contrast?a.opposite:ColorF(0xffffff);
            for(int i=0;i<2;++i){
                float cx=x+s*(.42f+i*.29f),cy=y+s*(.71f-i*.055f);
                a.stroke(Point2F(cx,cy-s*.39f),Point2F(cx,cy),s*.052f,note);
                a.dc->FillEllipse(D2D1::Ellipse(Point2F(cx-s*.07f,cy),s*.096f,s*.079f),a.brush(note));
            }
            a.stroke(Point2F(x+s*.44f,y+s*.32f),Point2F(x+s*.69f,y+s*.265f),s*.092f,note);
        }
        a.dc->DrawRoundedRectangle(tile,a.brush(a.v.contrast?a.opposite:ColorF(0xffffff,.28f)),.85f);
    }
};

// Never let explicit line breaks in remote metadata spill into the lyric area.
std::wstring singleRow(std::wstring_view text){
    std::wstring row(text.substr(0,512));
    if(!row.empty() && IS_HIGH_SURROGATE(row.back()))row.pop_back();
    for(auto& c:row)if(c<32||c==0x85||c==0x2028||c==0x2029)c=L' ';
    return row;
}

struct LyricRow {
    std::weak_ptr<const luma::Lines> lyrics;
    int current=-1;
    ComPtr<IDWriteTextLayout> layout;
    UINT rowCount{},units{};
    static constexpr float height=23;

    void update(Resources& resources,const MusicView& m,const luma::Line& line){
        if(layout && current==m.current && lyrics.lock()==m.lyrics)return;
        auto text=singleRow(line.text);
        auto* fmt=resources.format({Font::Title,17.5f,true});
        ComPtr<IDWriteTextLayout> shaped;
        check(resources.write->CreateTextLayout(text.data(),UINT32(text.size()),fmt,314.f,16384.f,&shaped));
        check(shaped->SetWordWrapping(DWRITE_WORD_WRAPPING_EMERGENCY_BREAK));
        check(shaped->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR));
        check(shaped->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,height,18.f));
        DWRITE_TEXT_METRICS metrics{};
        check(shaped->GetMetrics(&metrics));
        if(metrics.lineCount>1){
            check(shaped->SetFontSize(16.f,{0,UINT32(text.size())}));
            check(shaped->GetMetrics(&metrics));
        }
        rowCount=std::max(1u,metrics.lineCount);
        units=UINT(text.size());
        layout=shaped;
        lyrics=m.lyrics;current=m.current;
    }

    void draw(Art& a){
        const auto& m=a.v.music;
        a.focus(MusicLyrics,songLines);
        if(!m.lyrics||m.lyrics->empty()){
            layout.Reset();
            a.label(singleRow(m.status),Font::City,15,18,96,288,a.ink,true);
            a.stroke(Point2F(322,92),Point2F(326,96),1.7f,a.subtle);
            a.stroke(Point2F(326,96),Point2F(322,100),1.7f,a.subtle);
            return;
        }
        const auto& all=*m.lyrics;
        const bool singing=m.current>=0 && size_t(m.current)<all.size();
        auto next=singing?all.begin()+m.current+1:std::upper_bound(all.begin(),all.end(),m.timeMs,
            [](int64_t ms,const luma::Line& l){return ms<l.startMs;});
        if(!singing){
            layout.Reset();
            auto title=next==all.begin()?L"前奏":next==all.end()?L"尾奏":L"间奏";
            a.label(title,Font::Title,16,18,next==all.end()?94.f:83.f,314,a.ink,true);
        }else{
            const auto& line=all[size_t(m.current)];
            update(a.resources,m,line);
            // Map UTF-16 word timing through DirectWrite shaping. An emoji,
            // ligature or combining sequence lights as one visual cluster.
            const bool timed=!line.words.empty();
            float row=0,edge=0;
            if(timed){
                float pos=0;
                for(const auto& word:line.words){
                    if(m.timeMs<word.startMs)break;
                    if(m.timeMs<word.endMs){
                        pos+=float(word.text.size())*float(m.timeMs-word.startMs)/float(word.endMs-word.startMs);
                        break;
                    }
                    pos+=float(word.text.size());
                }
                DWRITE_HIT_TEST_METRICS hit{};
                float x{},y{};
                check(layout->HitTestTextPosition(std::min(UINT(pos),units),FALSE,&x,&y,&hit));
                const float part=std::clamp((pos-hit.textPosition)/std::max(1u,hit.length),0.f,1.f);
                edge=hit.left+hit.width*part;
                row=std::round(hit.top/height);
            }else if(rowCount>2){
                // For very long untimed LRC cues, advance by whole rows.
                const auto duration=std::max<int64_t>(1,line.endMs-line.startMs);
                row=std::floor(std::clamp(float(m.timeMs-line.startMs)/duration,0.f,1.f)*rowCount);
            }
            const float start=std::clamp(row,0.f,std::max(0.f,float(rowCount)-2));
            const float top=rowCount==1&&next==all.end()?82.f:71.f;
            auto origin=Point2F(18,top-start*height);
            constexpr auto area=Box{16,70,334,119};
            a.dc->PushAxisAlignedClip(area,D2D1_ANTIALIAS_MODE_ALIASED);
            a.drawText(layout.Get(),origin,17.5f,timed&&!a.v.contrast?alpha(a.ink,.76f):a.ink);
            if(timed&&!a.v.contrast){
                auto sweep=[&](Box band){
                    if(band.right<=band.left||band.bottom<=band.top)return;
                    a.dc->PushAxisAlignedClip(band,D2D1_ANTIALIAS_MODE_ALIASED);
                    a.dc->DrawTextLayout(origin,layout.Get(),a.brush(a.blue),D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
                    a.dc->PopAxisAlignedClip();
                };
                const float baseline=origin.y+row*height;
                sweep(RectF(16,70,334,baseline));
                sweep(RectF(16,baseline,18+edge,baseline+height));
            }
            a.dc->PopAxisAlignedClip();
            if(rowCount>1)return;
        }
        if(next!=all.end())a.label(singleRow(next->text),Font::Item,13.f,18,106,314,a.subtle,true);
    }
};

std::wstring songTime(int64_t ms){
    const auto sec=std::clamp<int64_t>(ms/1000,0,59999);
    return std::to_wstring(sec/60)+L":"+pairDigits(unsigned(sec%60));
}

void Art::music(){
    const auto& m=v.music;
    const auto& t=m.track;
    thread_local AlbumArt album;
    thread_local LyricRow cue;
    album.draw(*this);
    if(!t.connected){
        cue.layout.Reset();
        label(L"网易云音乐",Font::Title,20,110,53,216,ink,true);
        label(L"等待播放",Font::Item,14,110,78,216,subtle,true);
        focus(MusicLyrics,waitingAction);
        label(singleRow(m.status),Font::Item,13,110,108,205,ink,true);
        stroke(Point2F(322,105),Point2F(325,108),1.55f,subtle);
        stroke(Point2F(325,108),Point2F(322,111),1.55f,subtle);
        return;
    }
    label(singleRow(t.title),Font::City,16,78,28,211,ink,true);
    auto credit=!t.artist.empty()?singleRow(t.artist):!t.album.empty()?singleRow(t.album):L"网易云音乐";
    label(credit,Font::Item,13,78,49,211,subtle,true);

    // Each column is one real NetEase output peak, oldest to newest. Silence,
    // pause and unavailable meters collapse the columns to their baseline.
    for(size_t i=0;i<t.levels.size();++i){
        const float x=303.f+6.5f*float(i);
        const float radius=1.55f;
        const float h=2.2f+14.f*t.levels[i];
        dc->FillRoundedRectangle(RoundedRect(RectF(x-radius,39-h,x+radius,39+h),radius,radius),
                                 brush(t.playing?ink:subtle));
    }
    cue.draw(*this);

    // Preserve the rail and elapsed time even for streams with no duration.
    // Never turn a lyric cue or a fixed placeholder into an invented end time.
    const auto total=m.durationMs;
    auto elapsed=std::max<int64_t>(0,t.estimated?m.timeMs:t.positionMs);
    if(total>0)elapsed=std::min(elapsed,total);
    constexpr float left=18.f,right=178.f,y=133.f,r=1.85f;
    auto rail=[&](float end,float half,ColorF color){
        dc->FillRoundedRectangle(RoundedRect(RectF(left,y-half,end,y+half),half,half),brush(color));
    };
    rail(right,r+.55f,alpha(opposite,.20f));
    rail(right,r,alpha(ink,.38f));
    if(total>0)rail(left+2*r+(right-left-2*r)*float(elapsed)/float(total),r,ink);
    constexpr float size=11.5f;
    label(songTime(elapsed),Font::Numeral,size,left,147,78,subtle,true);
    if(total>0){
        auto txt=resources.layout({Font::Numeral,size,true},songTime(total),78);
        DWRITE_TEXT_METRICS metrics{};
        check(txt->GetMetrics(&metrics));
        drawText(txt.Get(),Point2F(right-metrics.width,107),size,subtle);
    }

    // A single rounded play glyph mirrors for the previous/next controls.
    thread_local ComPtr<ID2D1PathGeometry> triangle;
    if(!triangle){
        ComPtr<ID2D1PathGeometry> path;
        ComPtr<ID2D1GeometrySink> sink;
        check(resources.factory->CreatePathGeometry(&path));
        check(path->Open(&sink));
        sink->BeginFigure(Point2F(-5,-5.8f),D2D1_FIGURE_BEGIN_FILLED);
        sink->AddBezier(D2D1::BezierSegment(Point2F(-5,-7.4f),Point2F(-4,-7.8f),Point2F(-2.6f,-7)));
        sink->AddLine(Point2F(7,-1.4f));
        sink->AddBezier(D2D1::BezierSegment(Point2F(8.5f,-.5f),Point2F(8.5f,.5f),Point2F(7,1.4f)));
        sink->AddLine(Point2F(-2.6f,7));
        sink->AddBezier(D2D1::BezierSegment(Point2F(-4,7.8f),Point2F(-5,7.4f),Point2F(-5,5.8f)));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        check(sink->Close());
        triangle=path;
    }
    auto play=[&](float x,float direction,ColorF color){
        D2D1::Matrix3x2F base;
        dc->GetTransform(&base);
        dc->SetTransform(D2D1::Matrix3x2F::Scale(direction,1)*D2D1::Matrix3x2F::Translation(x,140)*base);
        dc->FillGeometry(triangle.Get(),brush(color));
        dc->SetTransform(base);
    };
    auto skip=[&](int id,Box box,float x,float dir,bool enabled){
        const auto col=alpha(ink,enabled?1.f:.34f);
        if(enabled&&v.pressed==id)disk(Point2F(x,140),16,alpha(ink,.22f));
        const float bar=x+dir*7;
        play(x-3*dir,dir,col);
        stroke(Point2F(bar,134),Point2F(bar,146),2.8f,col);
        focus(id,box,17);
    };
    skip(MusicPrev,backKey,214,-1,t.canPrev);
    skip(MusicNext,nextKey,312,1,t.canNext);
    const float radius=v.pressed==MusicPlay?14.5f:16.5f;
    disk(Point2F(263,140),radius,alpha(ink,t.canToggle?1.f:.37f));
    if(t.playing){
        for(float x:{259.5f,266.5f})
            dc->FillRoundedRectangle(RoundedRect(RectF(x-2,133.5f,x+2,146.5f),1.2f,1.2f),brush(opposite));
    }else play(263,1,opposite);
    focus(MusicPlay,playKey,18);
}

// WidgetArt.cpp local DIPs. The body of a loaded photo stays free for dragging.
int personalHit(const View& v,float x,float y){
    const float w=float(v.wideCard?wide:side);
    if(x<0||y<0||y>=side||x>=w)return None;
    const auto& p=v.personal;
    if(v.kind==Kind::Note){
        if(v.entry.active){
            if(inside({w-39,8,w-8,40},x,y))return NoteSave;
            if(inside({w-72,8,w-40,40},x,y))return NoteCancel;
            return None;
        }
        return y>39||x>w-42?NoteOpen:None;
    }
    if(v.kind==Kind::Photos){
        if(!p.photo)return inside({12,36,w-12,145},x,y)?PhotoBrowse:None;
        return x<w*.5f?PhotoBack:PhotoNext;
    }
    if(inside({w-37,7,w-7,39},x,y))return ShelfAdd;
    if(y>=8&&y<39&&p.total>personal::rows){
        if(x>=w-81&&x<w-59&&p.start>0)return ShelfBack;
        if(x>=w-59&&x<w-37&&p.start+personal::rows<p.total)return ShelfNext;
    }
    if(!p.total&&inside({12,42,w-12,149},x,y))return ShelfAdd;
    if(y>=42&&y<153&&x>9&&x<w-9){
        int row=int((y-42)/37);
        if(p.start+row<p.total)return (x>=w-38?ShelfRemove:ShelfFile)+row;
    }
    return None;
}

void Art::note(){
    const float w=float(v.wideCard?wide:side),width=w-34;
    const auto& e=v.entry;
    label(L"快速便签",Font::Title,16,17,24,w-88,ink,true);
    if(e.active){
        const float x=w-55;
        const auto cancel=v.hovered==NoteCancel?ink:subtle;
        stroke({x-4,20},{x+4,28},1.8f,cancel);
        stroke({x+4,20},{x-4,28},1.8f,cancel);
        disk({w-24,24},10.5f,ink);
        stroke({w-29,24},{w-25.5f,27.5f},1.9f,opposite);
        stroke({w-25.5f,27.5f},{w-19,20.5f},1.9f,opposite);
    }else{
        stroke({w-29,28},{w-20,19},3.2f,subtle);
        disk({w-31,30},1.f,subtle);
        stroke({w-25,31},{w-17,31},1.45f,subtle);
    }
    if(e.text.empty()){
        label(L"记下点什么…",Font::Item,14,17,53,width,alpha(ink,.74f),true);
        if(e.active&&e.caret)stroke({17,45},{17,62},1.33f,ink);
        return;
    }
    if(!e.active){
        ComPtr<IDWriteTextLayout> text;
        check(resources.write->CreateTextLayout(e.text.data(),UINT32(e.text.size()),
            resources.format({Font::Item,14.f,true}),width,108,&text));
        text->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        text->SetWordWrapping(DWRITE_WORD_WRAPPING_EMERGENCY_BREAK);
        text->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,21.f,15.25f);
        drawText(text.Get(),{17,43},14,ink);
        return;
    }
    const auto& p=v.personal;
    const float height=p.lineHeight;
    for(int i=0;i<int(p.lines.size());++i){
        const auto [start,len]=p.lines[i];
        const float y=43+(i+.5f)*height;
        if(y+height/2>152.f)break;
        const auto row=std::wstring_view(e.text).substr(start,len);
        auto line=resources.layout({Font::Item,14.f,true},row,width+3);
        auto offset=[&](int pos){
            if(!len||pos<=start)return 17.f;
            float x=0,top=0;DWRITE_HIT_TEST_METRICS hit{};
            line->HitTestTextPosition(UINT32(std::min(len,pos-start)-1),TRUE,&x,&top,&hit);
            return 17.f+std::clamp(x,0.f,width);
        };
        if(e.first<e.last&&e.first<=start+len&&e.last>start){
            const auto tint=v.contrast?alpha(ink,.35f):ColorF(0x137bf6,.46f);
            dc->FillRectangle(RectF(offset(e.first),y-height*.5f,e.last>start+len?17+width:
                offset(e.last),y+height*.5f),brush(tint));
        }
        if(!row.empty())drawText(line.Get(),{17,y-40},14,ink);
        const bool wraps=i+1<int(p.lines.size())&&p.lines[i+1].start==start+len;
        if(e.caret&&e.first==e.last&&e.cursor>=start&&e.cursor<=start+len&&
           !(wraps&&e.cursor==start+len)){
            const float x=offset(e.cursor);
            stroke({x,y-8},{x,y+8},1.33f,ink);
        }
    }
}

void Art::shelf(){
    const auto& p=v.personal;
    const float w=float(v.wideCard?wide:side);
    const bool many=p.total>personal::rows;
    label(many&&!v.wideCard?L"暂存架":L"文件暂存架",Font::Title,16,17,24,w-58,ink,true);
    const auto plus=v.hovered==ShelfAdd?ink:subtle;
    stroke({w-29,24},{w-15,24},1.9f,plus);
    stroke({w-22,17},{w-22,31},1.9f,plus);
    if(many){
        auto arrow=[&](float x,int d,bool enabled){
            const auto color=enabled?ink:alpha(ink,.36f);
            stroke({x-d*2,20},{x+d*2,24},1.55f,color);
            stroke({x+d*2,24},{x-d*2,28},1.55f,color);
        };
        arrow(w-70,-1,p.start>0);
        arrow(w-48,1,p.start+personal::rows<p.total);
    }
    if(!p.total||p.drop){
        const float x=w/2,y=p.drop?75.f:70.f;
        const auto tint=p.drop?ink:subtle;
        if(p.drop)dc->DrawRoundedRectangle(RoundedRect({9,9,w-9,159},19,19),brush(ink),1.6f);
        stroke({x,y-13},{x,y+3},2.1f,tint);
        stroke({x-5.5f,y-2.5f},{x,y+3},2.1f,tint);
        stroke({x+5.5f,y-2.5f},{x,y+3},2.1f,tint);
        for(float d:{-1.f,1.f}){
            stroke({x+d*13,y+2},{x+d*13,y+8},2.f,tint);
            stroke({x+d*13,y+8},{x+d*10,y+11},2.f,tint);
        }
        stroke({x-10,y+11},{x+10,y+11},2.f,tint);
        label(p.drop?L"松开即可暂存":p.status.empty()?L"将文件拖到这里":p.status,
              Font::City,14,x,105,w-26,ink);
        if(!p.drop)label(L"拖出复制 · 退出清空",Font::Item,11.5f,x,129,w-22,alpha(ink,.74f));
        return;
    }
    for(int i=0;i<personal::rows&&i+p.start<p.total;++i){
        const float y=60.f+i*37;
        const bool stale=p.stale==i+p.start;
        const bool over=v.hovered==ShelfFile+i;
        const ColorF tint=stale?red:over?ink:subtle;
        dc->FillRoundedRectangle(RoundedRect({17,y-10,33,y+10},3,3),brush(tint));
        for(int n=0;n<3;++n)stroke({20.5f,y-4.f+n*4},{n==2?26.f:29.5f,y-4.f+n*4},1.15f,alpha(opposite,.69f));
        label(p.names[i],Font::Item,13.5f,42,y,w-80,stale?red:ink,true);
        const auto color=v.hovered==ShelfRemove+i?ink:alpha(ink,.65f);
        stroke({w-27.5f,y-3.5f},{w-20.5f,y+3.5f},1.6f,color);
        stroke({w-27.5f,y+3.5f},{w-20.5f,y-3.5f},1.6f,color);
    }
}

void Art::photos(){
    const auto& p=v.personal;
    const float w=float(v.wideCard?wide:side);
    if(!p.photo){
        const float x=w/2;
        const auto r=RoundedRect(RectF(x-18,42,x+18,70),6,6);
        dc->DrawRoundedRectangle(r,brush(subtle),2);
        disk({x+8,50},3.25f,subtle);
        stroke({x-17,65},{x-6,54},1.8f,subtle);
        stroke({x-6,54},{x+9,69},1.8f,subtle);
        stroke({x+4,64},{x+10,58},1.8f,subtle);
        stroke({x+10,58},{x+17,65},1.8f,subtle);
        label(p.status.empty()?L"照片":p.status,Font::City,16,x,94,w-30,ink);
        label(L"选择照片文件夹",Font::Item,13,x,122,w-30,subtle);
        return;
    }
    const auto box=RoundedRect(RectF(7,7,w-7,161),21,21);
    ComPtr<ID2D1Device> device;
    dc->GetDevice(&device);
    auto draw=[&](const std::shared_ptr<personal::Photo>& image,float opacity){
        if(!image||opacity<=0)return;
        if(!image->texture)image->texture=std::make_shared<personal::Texture>();
        auto& cached=image->texture->latest;
        if(cached.device.Get()!=device.Get())std::swap(cached,image->texture->other);
        if(cached.device.Get()!=device.Get()){
            personal::Texture::Entry entry;
            entry.device=device;
            ComPtr<ID2D1Bitmap1> bitmap;
            const auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
            check(dc->CreateBitmap({image->width,image->height},image->pixels.data(),
                                    image->width*4,&props,&bitmap));
            check(dc->CreateBitmapBrush(bitmap.Get(),&entry.brush));
            cached=std::move(entry);
        }
        const float scale=std::max((w-14)/image->width,154.f/image->height);
        cached.brush->SetTransform(D2D1::Matrix3x2F::Scale(scale,scale)*
            D2D1::Matrix3x2F::Translation((w-scale*image->width)*.5f,(side-scale*image->height)*.5f));
        cached.brush->SetOpacity(opacity);
        dc->FillRoundedRectangle(box,cached.brush.Get());
    };
    draw(p.previous,1);
    draw(p.photo,p.fade);
    dc->DrawRoundedRectangle(box,brush(ColorF(0xffffff,.25f)),.8f);
    if((v.hovered==PhotoBack||v.hovered==PhotoNext)&&p.total>1){
        const int d=v.hovered==PhotoBack?-1:1;
        const float x=d<0?25.f:w-25;
        disk({x,84},10,ColorF(0x000000,.36f));
        stroke({x-2*d,80},{x+2*d,84},1.7f,ColorF(0xffffff));
        stroke({x+2*d,84},{x-2*d,88},1.7f,ColorF(0xffffff));
    }
}

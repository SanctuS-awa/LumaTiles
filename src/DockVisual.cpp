#include "DockVisual.h"
#include "Renderer.h"
#include <d2d1_1.h>
#include <d2d1effects.h>
#include <dwrite.h>
#include <wincodec.h>
#include <algorithm>
#include <cmath>

namespace dock {
namespace {
using Microsoft::WRL::ComPtr;
using luma::check;
using D2D1::ColorF;
using D2D1::Point2F;
using D2D1::RectF;
using D2D1::RoundedRect;
constexpr D2D1_PIXEL_FORMAT format{DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED};

ColorF systemColor(int id){
    COLORREF rgb=GetSysColor(id);
    return ColorF(GetRValue(rgb)/255.f,GetGValue(rgb)/255.f,GetBValue(rgb)/255.f);
}

ComPtr<IWICBitmapSource> copyIcon(IWICImagingFactory* wic,HICON icon){
    ComPtr<IWICBitmap> bitmap;
    if(!icon || FAILED(wic->CreateBitmapFromHICON(icon,&bitmap)))
        check(wic->CreateBitmapFromHICON(LoadIconW(nullptr,IDI_APPLICATION),&bitmap));
    ComPtr<IWICBitmapSource> source;
    check(WICConvertBitmapSource(GUID_WICPixelFormat32bppPBGRA,bitmap.Get(),&source));
    return source;
}

// Cache the silhouette shadow with each icon. Neither dialogue text nor Shell
// artwork is ever part of the texture sampled by the glass shader.
ComPtr<ID2D1Bitmap1> prepareIcon(ID2D1DeviceContext* dc,IWICImagingFactory* wic,
                                IWICBitmapSource* image,UINT side,UINT pad){
    ComPtr<IWICBitmapScaler> scaler;
    check(wic->CreateBitmapScaler(&scaler));
    check(scaler->Initialize(image,side,side,WICBitmapInterpolationModeFant));
    ComPtr<ID2D1Bitmap1> art,cache;
    const auto src=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,format);
    check(dc->CreateBitmapFromWicBitmap(scaler.Get(),src,&art));
    const auto dst=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET,format);
    check(dc->CreateBitmap(D2D1::SizeU(side+2*pad,side+2*pad),nullptr,0,dst,&cache));
    ComPtr<ID2D1Effect> shadow;
    check(dc->CreateEffect(CLSID_D2D1Shadow,&shadow));
    shadow->SetInput(0,art.Get());
    check(shadow->SetValue(D2D1_SHADOW_PROP_BLUR_STANDARD_DEVIATION,side*.0375f));
    check(shadow->SetValue(D2D1_SHADOW_PROP_COLOR,D2D1::Vector4F(0,0,0,.32f)));
    float p=float(pad);
    dc->SetTarget(cache.Get());
    dc->BeginDraw();
    dc->Clear(ColorF(0,0.f));
    dc->SetTransform(D2D1::Matrix3x2F::Translation(p,p+side*.028f));
    dc->DrawImage(shadow.Get());
    dc->SetTransform(D2D1::Matrix3x2F::Translation(p,p));
    dc->DrawImage(art.Get());
    check(dc->EndDraw());
    dc->SetTarget(nullptr);
    return cache;
}
}

struct DockVisual::State {
    ComPtr<IWICImagingFactory> wic;
    ComPtr<ID2D1Factory1> factory;
    ComPtr<IDWriteFactory> text;
    ComPtr<IDWriteTextFormat> title,gearSymbol;
    ComPtr<ID2D1DeviceContext> canvas;
    ComPtr<ID2D1SolidColorBrush> brush;
    std::vector<ComPtr<IWICBitmapSource>> sources;
    std::vector<ComPtr<ID2D1Bitmap1>> cache;
    float scale=0,padding=0;

    void prepare(luma::Renderer& renderer,float nextScale){
        if(!factory) check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,factory.GetAddressOf()));
        auto* dc=renderer.foreground(factory.Get());
        if(canvas.Get()!=dc){
            cache.clear();
            brush.Reset();
            canvas=dc;
        }
        if(!brush) check(dc->CreateSolidColorBrush(ColorF(ColorF::White),&brush));
        if(nextScale!=scale){
            title.Reset();
            gearSymbol.Reset();
            cache.clear();
            scale=nextScale;
        }
        if(sources.size()==cache.size()) return;
        ComPtr<ID2D1Device> device;
        dc->GetDevice(&device);
        ComPtr<ID2D1DeviceContext> builder;
        check(device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&builder));
        builder->SetDpi(96,96);
        // Twice the resting resolution gives four samples per resting pixel,
        // leaving headroom for enlargement without another Shell lookup.
        const UINT side=std::max(2L,2*std::lround(40.f*scale));
        const UINT pad=UINT(std::ceil(side*.15f));
        padding=float(pad)/side;
        cache.clear();
        for(auto& icon:sources)
            cache.push_back(prepareIcon(builder.Get(),wic.Get(),icon.Get(),side,pad));
    }

    void prepareText(ComPtr<IDWriteTextFormat>& face,const wchar_t* family,
                     DWRITE_FONT_WEIGHT weight,float size){
        if(face) return;
        if(!text) check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
                                             reinterpret_cast<IUnknown**>(text.GetAddressOf())));
        check(text->CreateTextFormat(family,nullptr,weight,DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,size*scale,L"zh-CN",&face));
        check(face->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER));
        check(face->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER));
        check(face->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
    }

    ID2D1SolidColorBrush* color(ColorF value){
        brush->SetColor(value);
        return brush.Get();
    }

    void focus(D2D1_ROUNDED_RECT rect){
        canvas->DrawRoundedRectangle(rect,color(ColorF(0,.85f)),4*scale);
        canvas->DrawRoundedRectangle(rect,color(ColorF(ColorF::White)),2*scale);
    }

    void addButton(const Tile& tile,bool contrast){
        const float x=tile.x,y=tile.y,s=scale;
        const float over=std::clamp((tile.pixels/s-40)/6,-1.f,1.f);
        const float w=(55+over)*s,h=(18+over*.5f)*s;
        auto plate=RoundedRect(RectF(x-w,y-h,x+w,y+h),11*s,11*s);
        canvas->FillRoundedRectangle(plate,color(contrast ? systemColor(COLOR_BTNFACE)
                                                          : ColorF(0xf8fbff,.79f+.09f*over)));
        const auto ink=contrast ? systemColor(COLOR_BTNTEXT) : ColorF(0x142335);
        const auto mark=contrast ? ink : ColorF(0x0959b8);
        const float cx=x-34*s, r=(7+.55f*over)*s;
        canvas->FillRoundedRectangle(RoundedRect(RectF(cx-s,y-r,cx+s,y+r),s,s),color(mark));
        canvas->FillRoundedRectangle(RoundedRect(RectF(cx-r,y-s,cx+r,y+s),s,s),color(mark));
        canvas->DrawTextW(L"添加应用",4,title.Get(),RectF(x-23*s,y-h,x+47*s,y+h),color(ink));
        if(tile.focused) focus(plate);
    }

    void settingsButton(const Tile& tile,float light,bool contrast){
        const float x=tile.x,y=tile.y,s=scale,r=tile.pixels*.5f;
        const float divider=x-26*s;
        const auto ink=contrast?systemColor(COLOR_BTNTEXT):ColorF(0x142b46);
        canvas->DrawLine(Point2F(divider,y-15*s),Point2F(divider,y+15*s),
                         color(contrast?ink:ColorF(0x0e2036,.24f)),s);
        if(!contrast)canvas->DrawLine(Point2F(divider+s,y-15*s),Point2F(divider+s,y+15*s),
                                      color(ColorF(ColorF::White,.44f)),s);
        auto plate=RoundedRect(RectF(x-r,y-r,x+r,y+r),12*s,12*s);
        canvas->FillRoundedRectangle(plate,color(contrast?systemColor(COLOR_BTNFACE)
                                                        :ColorF(0xf8fbff,.64f+.28f*light)));
        canvas->DrawRoundedRectangle(plate,color(contrast?ink:ColorF(ColorF::White,.38f)),.8f*s);
        // Keep the system glyph crisp at rest, and reuse the cached typeface in flight.
        const auto centre=Point2F(x,y);
        const float z=tile.pixels/(36*s);
        D2D1_MATRIX_3X2_F prior;
        canvas->GetTransform(&prior);
        canvas->SetTransform(D2D1::Matrix3x2F::Scale(z,z,centre)*
                             D2D1::Matrix3x2F::Rotation(18*light,centre));
        canvas->DrawTextW(L"\uE713",1,gearSymbol.Get(),RectF(x-r,y-r,x+r,y+r),
                          color(ink),D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
        canvas->SetTransform(prior);
        if(tile.focused)focus(plate);
    }

    void icon(const Tile& tile,size_t index){
        if(tile.pixels<=0) return;
        const float x=tile.x,y=tile.y,half=tile.pixels*(.5f+padding);
        auto area=RectF(x-half,y-half,x+half,y+half);
        canvas->DrawBitmap(cache[index].Get(),&area,1,D2D1_INTERPOLATION_MODE_MULTI_SAMPLE_LINEAR,nullptr);
        if(tile.focused){
            const float r=tile.pixels*.5f+3*scale;
            focus(RoundedRect(RectF(x-r,y-r,x+r,y+r),10*scale,10*scale));
        }
    }

    void draw(const Overlay& o){
        if(o.showEmpty)prepareText(title,L"Microsoft YaHei UI",DWRITE_FONT_WEIGHT_SEMI_BOLD,15.f);
        prepareText(gearSymbol,L"Segoe Fluent Icons",DWRITE_FONT_WEIGHT_NORMAL,20.f);
        canvas->BeginDraw();
        settingsButton(o.gear,o.gearLight,o.highContrast);
        if(o.showEmpty) addButton(o.empty,o.highContrast);
        const size_t n=std::min(o.icons.size(),cache.size());
        for(size_t i=0;i<n;i++)
            if(int(i)!=o.front) icon(o.icons[i],i);
        if(o.front>=0 && size_t(o.front)<n) icon(o.icons[o.front],o.front);
        if(o.insertX>=0){
            float x=o.insertX,y=o.empty.y,s=scale;
            if(y<=0) y=canvas->GetSize().height*.5f;
            if(o.showEmpty){
                focus(RoundedRect(RectF(o.empty.x-58*s,y-21*s,o.empty.x+58*s,y+21*s),13*s,13*s));
            } else {
                auto mark=RoundedRect(RectF(x-1.5f*s,y-19*s,x+1.5f*s,y+19*s),1.5f*s,1.5f*s);
                canvas->DrawRoundedRectangle(mark,color(ColorF(0,.6f)),2*s);
                canvas->FillRoundedRectangle(mark,color(ColorF(ColorF::White)));
            }
        }
        check(canvas->EndDraw());
    }
};

DockVisual::DockVisual():state(std::make_unique<State>()){}
DockVisual::~DockVisual()=default;

void DockVisual::setIcons(const std::vector<HICON>& icons){
    auto& d=*state;
    if(!d.wic) check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&d.wic)));
    std::vector<ComPtr<IWICBitmapSource>> sources;
    for(auto icon:icons) sources.push_back(copyIcon(d.wic.Get(),icon));
    d.sources=std::move(sources);
    d.cache.clear();
}

void DockVisual::draw(luma::Renderer& renderer,const Overlay& overlay){
    state->prepare(renderer,overlay.scale);
    state->draw(overlay);
}
}

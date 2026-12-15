#include "Scenes.h"
#include <wincodec.h>
#include <algorithm>
#include <cmath>
#include <filesystem>

namespace luma {
std::wstring photo(int index){
    wchar_t path[MAX_PATH]{};
    GetWindowsDirectoryW(path,MAX_PATH);
    const auto folder=index<20 ? L"Windows" : index<32 ? L"ThemeC" : L"ThemeD";
    return std::wstring(path)+L"\\Web\\Wallpaper\\"+folder+L"\\img"+std::to_wstring(index)+L".jpg";
}
namespace {
void decode(const std::wstring& path,unsigned w,unsigned h,std::vector<uint32_t>& out){
    ComPtr<IWICImagingFactory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)));
    ComPtr<IWICBitmapDecoder> decoder;
    check(factory->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,&decoder));
    ComPtr<IWICBitmapFrameDecode> image; check(decoder->GetFrame(0,&image));
    UINT iw,ih; check(image->GetSize(&iw,&ih));
    if(!iw || !ih || iw>65535 || ih>65535) throw std::runtime_error("invalid photo");
    double ratio=std::min(double(iw)/w,double(ih)/h);
    int cw=std::max(1,int(w*ratio)),ch=std::max(1,int(h*ratio));
    WICRect crop{(int(iw)-cw)/2,(int(ih)-ch)/2,cw,ch};
    ComPtr<IWICBitmapClipper> clip; check(factory->CreateBitmapClipper(&clip));
    check(clip->Initialize(image.Get(),&crop));
    ComPtr<IWICBitmapScaler> scaled; check(factory->CreateBitmapScaler(&scaled));
    check(scaled->Initialize(clip.Get(),w,h,WICBitmapInterpolationModeFant));
    ComPtr<IWICFormatConverter> convert; check(factory->CreateFormatConverter(&convert));
    check(convert->Initialize(scaled.Get(),GUID_WICPixelFormat32bppBGR,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));
    check(convert->CopyPixels(nullptr,w*4,w*h*4,reinterpret_cast<BYTE*>(out.data())));
}
uint32_t mix(uint32_t a,uint32_t b,float t){
    if(t<=0) return a;
    if(t>=1) return b;
    unsigned u=unsigned(t*256);
    auto pair=[&](uint32_t mask){return ((((a&mask)*(256-u)+(b&mask)*u)>>8)&mask);};
    return pair(0xff00ff)|pair(0x00ff00);
}
void drawChart(int id,int w,int h,std::vector<uint32_t>& out){
    // Everything on the chart is backdrop content, including the fine grid.
    // Logical chart coordinates preserve line weight across aspect ratios.
    constexpr uint32_t paper=0xf6f4ed, ink=0x112337;
    float scale=std::min(w/840.f,h/540.f);
    BITMAPINFO bmi{}; bmi.bmiHeader={sizeof(BITMAPINFOHEADER),w,-h,1,32,BI_RGB};
    void* pixels=nullptr;
    HDC dc=CreateCompatibleDC(nullptr);
    HBITMAP dib=CreateDIBSection(dc,&bmi,DIB_RGB_COLORS,&pixels,nullptr,0);
    if(!dc || !dib){if(dc)DeleteDC(dc); if(dib)DeleteObject(dib);throw std::runtime_error("chart bitmap");}
    auto old=SelectObject(dc,dib);
    auto dest=static_cast<uint32_t*>(pixels);
    const bool dark=id==2;
    for(int j=0;j<h;j++){
        float y=(j+.5f-h*.5f)/scale;
        float bend=std::sin(y*.011f)*46.f;
        for(int i=0;i<w;i++){
            float x=(i+.5f-w*.5f)/scale;
            uint32_t bg=dark?0x0e1b2a:paper;
            auto line=[&](float distance,float thickness){return .5f+(thickness*.5f-std::abs(distance))*scale;};
            if(id==0){
                float r=x-.36f*y-bend;
                constexpr float ends[]={-179,-157,-144,-99,-64,-50,-9,15,28,81,95,142,149,166};
                constexpr uint32_t colors[]={ink,paper,0x195fae,0x6dbebb,paper,ink,0xe75937,paper,0xf5b043,paper,0x225395,paper,ink,paper};
                for(int k=0;k<14;k++) if(r>ends[k]-1.f)
                    bg=mix(bg,colors[k],.5f+(r-ends[k])*scale*.8f);
                float circle=std::hypot(x-48,y+6);
                bg=mix(bg,circle<186?0x1b2c36:0x3b4546,line(circle-186,1));
                bg=mix(bg,ink,line(circle-204,.8f));
                bg=mix(bg,ink,line(circle-212,.7f));
                if(std::abs(y)<90)
                    bg=mix(bg,ink,line(std::remainder(y,15.f),.72f)*.3f);
            }else if(id==3){
                float gx=std::abs(std::remainder(x,6.f)),gy=std::abs(std::remainder(y,6.f));
                bg=mix(0xfafafa,0x161616,line(std::min(gx,gy),1.1f));
                bg=mix(bg,0xda3c29,line(x+.43f*y,2.4f));
            }else{
                float a=x+y*.44f;
                float cell=std::abs(std::remainder(a,56.f));
                bg=mix(bg,dark?0x344960:0xd9dfe0,line(cell,1));
                bg=mix(bg,dark?0xf4e9da:0x182532,line(cell,5)*(std::abs(a)<80.f));
                float dist=std::hypot(x+3,y-6);
                bg=mix(bg,dark?0x96c7f2:0x1d5f98,line(dist-142,15));
                bg=mix(bg,dark?0xe29b72:0xdf6436,line(dist-175,3));
                bg=mix(bg,dark?0x89a8b6:0x768c93,line(y-8,.85f));
            }
            dest[j*w+i]=bg;
        }
    }
    SetBkMode(dc,TRANSPARENT);
    SetTextColor(dc,dark?RGB(229,239,245):RGB(19,36,49));
    auto label=[&](float x,float y,int size,const wchar_t* str,const wchar_t* face,int weight,UINT align){
        auto font=CreateFontW(-int(size*scale),0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
            OUT_TT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,face);
        auto prior=SelectObject(dc,font); SetTextAlign(dc,align);
        TextOutW(dc,int(w*.5f+x*scale),int(h*.5f+y*scale),str,lstrlenW(str));
        SelectObject(dc,prior); DeleteObject(font);
    };
    if(id!=3){
        label(-389,-235,16,L"L U M A",L"Segoe UI",600,TA_LEFT);
        label(389,-235,15,id==0?L"01    Spectrum":dark?L"03    Night":L"02    Daylight",L"Segoe UI",600,TA_RIGHT);
        label(-389,202,14,L"按住玻璃拖动",L"Microsoft YaHei UI",500,TA_LEFT);
        label(389,202,14,L"Q   折射对照",L"Microsoft YaHei UI",500,TA_RIGHT);
    }
    GdiFlush(); memcpy(out.data(),dest,size_t(w)*h*4);
    SelectObject(dc,old);DeleteObject(dib);DeleteDC(dc);
}
}
void Scene::load(ID3D11Device* device,int id,unsigned width,unsigned height,const std::wstring& path){
    std::vector<uint32_t> pixels(size_t(width)*height);
    if(id==4 || id==5) decode(id==4?photo(29):path,width,height,pixels);
    else drawChart(id,int(width),int(height),pixels);
    D3D11_TEXTURE2D_DESC desc{};desc.Width=width;desc.Height=height;desc.ArraySize=desc.SampleDesc.Count=1;
    desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
    desc.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;
    ComPtr<ID3D11Texture2D> image;check(device->CreateTexture2D(&desc,nullptr,&image));
    ComPtr<ID3D11DeviceContext> ctx;device->GetImmediateContext(&ctx);
    ctx->UpdateSubresource(image.Get(),0,nullptr,pixels.data(),width*4,0);
    ComPtr<ID3D11ShaderResourceView> srv;
    check(device->CreateShaderResourceView(image.Get(),nullptr,&srv));
    ctx->GenerateMips(srv.Get());texture=srv;w=width;h=height;
}
}

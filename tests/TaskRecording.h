#pragma once
#include "WindowCapture.h"
#include "../src/widgets/Layout.h"
#include <chrono>
#include <future>
#include <thread>
#include <type_traits>

namespace window_probe {
// Only a reminder window can be recorded in full. The passive specialization
// for music never transfers an entire texture to a CPU-readable resource.
inline bool recordWidget(const auto& owner,HWND w,const std::filesystem::path& gifPath,auto toggle){
    constexpr bool meterOnly=std::is_same_v<decltype(toggle),std::nullptr_t>;
    namespace dx=winrt::Windows::Graphics::DirectX;
    using namespace winrt::Windows::Graphics::Capture;
    using winrt::check_hresult;
    using winrt::com_ptr;
    auto check=[](bool ok,const char* message){if(!ok)throw std::runtime_error(message);};
    wchar_t title[64]{};
    check(owner.owns(w)&&IsWindowVisible(w)&&GetWindowTextW(w,title,64)&&
          !wcscmp(title,meterOnly?L"LumaWidgets.Music":L"LumaWidgets.Tasks"),"missing isolated card");
    com_ptr<ID3D11Device> gpu;
    com_ptr<ID3D11DeviceContext> context;
    check_hresult(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,gpu.put(),nullptr,context.put()));
    com_ptr<::IInspectable> inspect;
    check_hresult(CreateDirect3D11DeviceFromDXGIDevice(gpu.as<IDXGIDevice>().get(),inspect.put()));
    auto wrapped=inspect.as<dx::Direct3D11::IDirect3DDevice>();
    auto factory=winrt::get_activation_factory<GraphicsCaptureItem,IGraphicsCaptureItemInterop>();
    GraphicsCaptureItem item{nullptr};
    check(owner.owns(w),"lost test window");
    check_hresult(factory->CreateForWindow(w,winrt::guid_of<GraphicsCaptureItem>(),winrt::put_abi(item)));
    auto size=item.Size();
    check(size.Width>0&&size.Height>0&&INT64(size.Width)*size.Height<=1024*1024,"capture dimensions");
    auto pool=Direct3D11CaptureFramePool::CreateFreeThreaded(wrapped,
        dx::DirectXPixelFormat::B8G8R8A8UIntNormalized,2,size);
    auto session=pool.CreateCaptureSession(item);
    session.IsCursorCaptureEnabled(false);
    session.StartCapture();
    D3D11_BOX box{0,0,0,UINT(size.Width),UINT(size.Height),1};
    if constexpr(meterOnly){
        // In MusicArt.inl text ends at x=289 and the first lyric starts at
        // y=70. Read only x=[297,336), y=[19,59) DIP around the five bars.
        constexpr int height=widgets::side+2*widgets::margin;
        constexpr int width=widgets::wide+2*widgets::margin;
        check(size.Height>=height/2 && std::abs(size.Width-MulDiv(size.Height,width,height))<=4,
              "unexpected music geometry");
        auto x=[&](int p){return UINT(size.Width/2+MulDiv(p-widgets::wide/2,size.Height,height));};
        auto y=[&](int p){return UINT(size.Height/2+MulDiv(p-widgets::side/2,size.Height,height));};
        box={x(297),y(19),0,x(336),y(59),1};
    }
    const UINT sw=box.right-box.left,sh=box.bottom-box.top;
    using namespace std::chrono_literals;
    using Clock=std::chrono::steady_clock;
    constexpr unsigned count=65;
    const UINT stride=4*sw,bytes=stride*sh;
    std::vector<std::vector<BYTE>> shots;
    shots.reserve(count);
    com_ptr<ID3D11Texture2D> staging;
    bool meterChanged=false;
    auto previous=GetPropW(w,L"MusicMeter");
    auto read=[&]{
        check(owner.owns(w),"lost isolated card");
        if constexpr(meterOnly){
            if(!GetPropW(w,L"MusicConnected"))return false;
            const auto level=GetPropW(w,L"MusicMeter");
            meterChanged|=level!=previous;
            previous=level;
        }
        auto frame=pool.TryGetNextFrame();
        if(!frame)return false;
        // Consume the most recent display sample, skipping stale queued frames.
        if(auto next=pool.TryGetNextFrame())frame=std::move(next);
        auto access=frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
        com_ptr<ID3D11Texture2D> texture;
        check_hresult(access->GetInterface(__uuidof(ID3D11Texture2D),texture.put_void()));
        D3D11_TEXTURE2D_DESC desc{};
        texture->GetDesc(&desc);
        check(desc.Width>=box.right&&desc.Height>=box.bottom&&desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM&&
              size.Width==frame.ContentSize().Width&&size.Height==frame.ContentSize().Height,"frame geometry");
        desc.Width=sw;desc.Height=sh;desc.BindFlags=0;desc.MiscFlags=0;
        desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        if(!staging)check_hresult(gpu->CreateTexture2D(&desc,nullptr,staging.put()));
        context->CopySubresourceRegion(staging.get(),0,0,0,0,texture.get(),0,&box);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check_hresult(context->Map(staging.get(),0,D3D11_MAP_READ,0,&mapped));
        shots.emplace_back(bytes);
        for(UINT y=0;y<sh;++y)
            memcpy(shots.back().data()+stride*y,static_cast<const BYTE*>(mapped.pData)+mapped.RowPitch*y,stride);
        context->Unmap(staging.get(),0);
        return true;
    };
    const auto deadline=Clock::now()+3s;
    while(!read()){
        check(Clock::now()<deadline,"no rendered test window");
        Sleep(10);
    }
    const auto start=Clock::now();
    std::future<void> actions;
    if constexpr(!meterOnly)actions=std::async(std::launch::async,[&]{
        for(auto delay:{300ms,1500ms}){
            std::this_thread::sleep_until(start+delay);
            check(owner.owns(w),"lost task child before click");
            toggle();
        }
    });
    for(unsigned i=1;i<count;++i){
        std::this_thread::sleep_until(start+i*40ms);
        if(!read())shots.push_back(shots.back());
    }
    if constexpr(!meterOnly)actions.get();
    session.Close();
    pool.Close();
    check(owner.owns(w),"lost isolated card before export");

    // Quantize a small contact sheet sampled from the entire recording. A
    // shared palette avoids flickering in the desktop artwork between frames.
    auto wic=winrt::create_instance<IWICImagingFactory>(CLSID_WICImagingFactory);
    auto bitmap=[&](std::vector<BYTE>& data){
        com_ptr<IWICBitmap> source;
        check_hresult(wic->CreateBitmapFromMemory(sw,sh,GUID_WICPixelFormat32bppPBGRA,
                      stride,bytes,data.data(),source.put()));
        return source;
    };
    std::vector<BYTE> samples(bytes);
    for(UINT i=0;i<sw*sh;++i)memcpy(samples.data()+4*i,shots[i%count].data()+4*i,4);
    com_ptr<IWICPalette> colors;
    check_hresult(wic->CreatePalette(colors.put()));
    check_hresult(colors->InitializeFromBitmap(bitmap(samples).get(),256,TRUE));
    UINT entries{};
    check_hresult(colors->GetColorCount(&entries));
    com_ptr<IWICStream> stream;
    check_hresult(wic->CreateStream(stream.put()));
    check_hresult(stream->InitializeFromFilename(gifPath.c_str(),GENERIC_WRITE));
    com_ptr<IWICBitmapEncoder> gif;
    check_hresult(wic->CreateEncoder(GUID_ContainerFormatGif,nullptr,gif.put()));
    check_hresult(gif->Initialize(stream.get(),WICBitmapEncoderNoCache));
    check_hresult(gif->SetPalette(colors.get()));
    com_ptr<IWICMetadataQueryWriter> writer;
    check_hresult(gif->GetMetadataQueryWriter(writer.put()));
    BYTE app[]={'N','E','T','S','C','A','P','E','2','.','0'},loop[]={3,1,0,0,0};
    PROPVARIANT extension{};
    extension.vt=VT_VECTOR|VT_UI1;
    extension.caub={sizeof(app),app};
    check_hresult(writer->SetMetadataByName(L"/appext/application",&extension));
    extension.caub={sizeof(loop),loop};
    check_hresult(writer->SetMetadataByName(L"/appext/data",&extension));
    writer=nullptr;
    for(auto& shot:shots){
        com_ptr<IWICFormatConverter> indexed;
        check_hresult(wic->CreateFormatConverter(indexed.put()));
        check_hresult(indexed->Initialize(bitmap(shot).get(),GUID_WICPixelFormat8bppIndexed,
                      WICBitmapDitherTypeNone,colors.get(),50.0,WICBitmapPaletteTypeCustom));
        com_ptr<IWICBitmapFrameEncode> image;
        check_hresult(gif->CreateNewFrame(image.put(),nullptr));
        check_hresult(image->Initialize(nullptr));
        check_hresult(image->SetSize(sw,sh));
        auto format=GUID_WICPixelFormat8bppIndexed;
        check_hresult(image->SetPixelFormat(&format));
        com_ptr<IWICMetadataQueryWriter> meta;
        check_hresult(image->GetMetadataQueryWriter(meta.put()));
        PROPVARIANT v{};
        v.vt=VT_UI2;v.uiVal=4;
        check_hresult(meta->SetMetadataByName(L"/grctlext/Delay",&v));
        v.vt=VT_UI1;v.bVal=2;
        check_hresult(meta->SetMetadataByName(L"/grctlext/Disposal",&v));
        v.bVal=BYTE(entries-1);
        check_hresult(meta->SetMetadataByName(L"/grctlext/TransparentColorIndex",&v));
        v.vt=VT_BOOL;v.boolVal=VARIANT_TRUE;
        check_hresult(meta->SetMetadataByName(L"/grctlext/TransparencyFlag",&v));
        check_hresult(image->WriteSource(indexed.get(),nullptr));
        check_hresult(image->Commit());
    }
    check_hresult(gif->Commit());
    return meterChanged;
}

inline void recordTasks(const auto& owner,HWND w,const std::filesystem::path& gifPath,auto toggle){
    recordWidget(owner,w,gifPath,toggle);
}

inline bool recordMeter(const auto& owner,HWND w,const std::filesystem::path& gifPath){
    return recordWidget(owner,w,gifPath,nullptr);
}
}

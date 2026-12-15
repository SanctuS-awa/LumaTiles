#pragma once
// Test-only WGC. Ownership is checked before binding and before saving. No
// desktop capture or pixel replacement, including the area outside the region.
#include <d3d11.h>
#include <wincodec.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <algorithm>
#include <filesystem>
#include <stdexcept>
#include <vector>

namespace window_probe {
struct Capture {
    UINT width,height;
    std::vector<BYTE> pixels;
};

inline Capture capture(const auto& owner, HWND w, const std::filesystem::path& path) {
    namespace dx=winrt::Windows::Graphics::DirectX;
    using namespace winrt::Windows::Graphics::Capture;
    using winrt::check_hresult;
    using winrt::com_ptr;
    auto check=[](bool ok,const char* message){if(!ok)throw std::runtime_error(message);};
    check(owner.owns(w)&&IsWindowVisible(w),"missing test window");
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
    check(size.Width>0&&size.Height>0&&size.Width<=4096&&size.Height<=4096,"capture dimensions");
    auto pool=Direct3D11CaptureFramePool::CreateFreeThreaded(wrapped,
        dx::DirectXPixelFormat::B8G8R8A8UIntNormalized,2,size);
    auto session=pool.CreateCaptureSession(item);
    session.IsCursorCaptureEnabled(false);
    session.StartCapture();
    const auto sw=UINT(size.Width),sh=UINT(size.Height);
    std::vector<BYTE> pixels(sw*sh*4);
    const auto deadline=GetTickCount64()+2800;
    auto ready=[&]{
        auto frame=pool.TryGetNextFrame();
        if(!frame)return false;
        auto access=frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
        com_ptr<ID3D11Texture2D> texture,staging;
        check_hresult(access->GetInterface(__uuidof(ID3D11Texture2D),texture.put_void()));
        D3D11_TEXTURE2D_DESC desc{};
        texture->GetDesc(&desc);
        check(desc.Width>=sw&&desc.Height>=sh&&desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM&&
              size.Width==frame.ContentSize().Width&&size.Height==frame.ContentSize().Height,"frame geometry");
        desc.Width=sw;desc.Height=sh;desc.BindFlags=0;desc.MiscFlags=0;
        desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check_hresult(gpu->CreateTexture2D(&desc,nullptr,staging.put()));
        D3D11_BOX box{0,0,0,sw,sh,1};
        context->CopySubresourceRegion(staging.get(),0,0,0,0,texture.get(),0,&box);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check_hresult(context->Map(staging.get(),0,D3D11_MAP_READ,0,&mapped));
        for(UINT y=0;y<sh;++y){
            auto src=static_cast<const BYTE*>(mapped.pData)+mapped.RowPitch*y;
            auto dst=pixels.data()+4*sw*y;
            for(UINT x=0;x<sw;++x,src+=4,dst+=4){
                auto a=dst[3]=src[3];
                for(int i=0;i<3;++i)dst[i]=a?BYTE(std::min(255,(src[i]*255+a/2)/a)):0;
            }
        }
        context->Unmap(staging.get(),0);
        frame.Close();
        return pixels[(sw*(sh/2)+sw/2)*4+3]>200;
    };
    while(!ready()){
        check(GetTickCount64()<deadline,"no rendered window pixels");
        Sleep(40);
    }
    session.Close();
    pool.Close();
    check(owner.owns(w),"lost isolated window");
    auto wic=winrt::create_instance<IWICImagingFactory>(CLSID_WICImagingFactory);
    com_ptr<IWICStream> stream;
    check_hresult(wic->CreateStream(stream.put()));
    check_hresult(stream->InitializeFromFilename(path.c_str(),GENERIC_WRITE));
    com_ptr<IWICBitmapEncoder> png;
    check_hresult(wic->CreateEncoder(GUID_ContainerFormatPng,nullptr,png.put()));
    check_hresult(png->Initialize(stream.get(),WICBitmapEncoderNoCache));
    com_ptr<IWICBitmapFrameEncode> image;
    check_hresult(png->CreateNewFrame(image.put(),nullptr));
    check_hresult(image->Initialize(nullptr));
    check_hresult(image->SetSize(sw,sh));
    auto format=GUID_WICPixelFormat32bppBGRA;
    check_hresult(image->SetPixelFormat(&format));
    check(format==GUID_WICPixelFormat32bppBGRA,"PNG format");
    check_hresult(image->WritePixels(sh,sw*4,UINT(pixels.size()),pixels.data()));
    check_hresult(image->Commit());
    check_hresult(png->Commit());
    return {sw,sh,std::move(pixels)};
}
}

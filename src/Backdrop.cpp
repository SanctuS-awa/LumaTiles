#include "Backdrop.h"

#include <d3d11_3.h>
#include <d3dcompiler.h>
#include <shobjidl.h>
#include <wincodec.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace luma {
namespace {
using Microsoft::WRL::ComPtr;
using winrt::check_hresult;
using namespace winrt::Windows::Graphics::Capture;
namespace directx = winrt::Windows::Graphics::DirectX;
using SurfaceAccess = ::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess;
constexpr int poolSize = 2;
constexpr DXGI_FORMAT pixelFormat = DXGI_FORMAT_B8G8R8A8_UNORM;
using Pixel = std::uint32_t;

int width(RECT rect) { return rect.right - rect.left; }
int height(RECT rect) { return rect.bottom - rect.top; }

RECT displayRect(HMONITOR monitor) {
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (!monitor || !GetMonitorInfoW(monitor, &info) || IsRectEmpty(&info.rcMonitor))
        winrt::throw_hresult(E_INVALIDARG);
    return info.rcMonitor;
}

std::wstring failure(const wchar_t* stage, HRESULT hr) {
    wchar_t code[16]{};
    swprintf_s(code, L" (0x%08lX)", static_cast<unsigned long>(hr));
    return std::wstring(stage) + code;
}

std::wstring wallpaperPath(IDesktopWallpaper* shell, RECT screen) {
    UINT count{};
    check_hresult(shell->GetMonitorDevicePathCount(&count));
    for (UINT index = 0; index < count; ++index) {
        LPWSTR id{};
        check_hresult(shell->GetMonitorDevicePathAt(index, &id));
        std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> freeId(id, CoTaskMemFree);
        RECT rect{};
        if (shell->GetMonitorRECT(id, &rect) != S_OK || !EqualRect(&screen, &rect))
            continue; // Includes displays remembered by the shell but detached.
        LPWSTR path{};
        const HRESULT hr = shell->GetWallpaper(id, &path);
        std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> freePath(path, CoTaskMemFree);
        check_hresult(hr);
        return path ? path : L"";
    }
    winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_NOT_FOUND));
}

// Compute the layout in desktop pixels. Clip after scaling so both sides of
// a spanned image use exactly the same sampling grid, even at negative X/Y.
RECT layout(RECT screen, DESKTOP_WALLPAPER_POSITION mode, int w, int h) {
    RECT target = screen;
    if (mode == DWPOS_STRETCH) return screen;
    if (mode == DWPOS_TILE) return {0, 0, w, h};
    if (mode == DWPOS_SPAN) {
        target.left = GetSystemMetrics(SM_XVIRTUALSCREEN);
        target.top = GetSystemMetrics(SM_YVIRTUALSCREEN);
        target.right = target.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        target.bottom = target.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    }
    if (mode != DWPOS_CENTER) {
        const double sx = double(width(target)) / w, sy = double(height(target)) / h;
        const double k = mode == DWPOS_FIT ? std::min(sx, sy) : std::max(sx, sy);
        if (k * w > 65535 || k * h > 65535) winrt::throw_hresult(E_BOUNDS);
        w = std::max(1L, std::lround(k * w));
        h = std::max(1L, std::lround(k * h));
    }
    const LONG x = target.left + (width(target) - w) / 2;
    const LONG y = target.top + (height(target) - h) / 2;
    return {x, y, x + w, y + h};
}

int tileOffset(int position, int period) {
    const int rem = position % period;
    return rem < 0 ? rem + period : rem;
}

void drawWallpaper(const std::wstring& file, DESKTOP_WALLPAPER_POSITION mode,
                   RECT screen, std::vector<Pixel>& pixels) {
    ComPtr<IWICImagingFactory> factory;
    check_hresult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&factory)));
    ComPtr<IWICBitmapDecoder> decoder;
    check_hresult(factory->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ,
                  WICDecodeMetadataCacheOnDemand, &decoder));
    ComPtr<IWICBitmapFrameDecode> frame;
    check_hresult(decoder->GetFrame(0, &frame));
    UINT w{}, h{};
    check_hresult(frame->GetSize(&w, &h));
    if (!w || !h || w > 65535 || h > 65535 || uint64_t(w) * h > 128ull * 1024 * 1024)
        winrt::throw_hresult(E_BOUNDS);
    const RECT image = layout(screen, mode, int(w), int(h));
    ComPtr<IWICBitmapSource> source = frame;
    if (int(w) != width(image) || int(h) != height(image)) {
        ComPtr<IWICBitmapScaler> scaler;
        check_hresult(factory->CreateBitmapScaler(&scaler));
        check_hresult(scaler->Initialize(frame.Get(), width(image), height(image),
                                         WICBitmapInterpolationModeFant));
        source = scaler;
    }
    ComPtr<IWICFormatConverter> converter;
    check_hresult(factory->CreateFormatConverter(&converter));
    check_hresult(converter->Initialize(source.Get(), GUID_WICPixelFormat32bppPBGRA,
                  WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom));
    const Pixel background = pixels.front();
    const int stride = width(screen);
    if (mode == DWPOS_TILE) {
        std::vector<Pixel> tile(size_t(w) * h);
        check_hresult(converter->CopyPixels(nullptr, w * 4, w * h * 4,
                                            reinterpret_cast<BYTE*>(tile.data())));
        for (int y = 0; y < height(screen); ++y) {
            const auto* row = tile.data() + size_t(tileOffset(screen.top + y, int(h))) * w;
            for (int x = 0; x < stride;) {
                const int start = tileOffset(screen.left + x, int(w));
                const int length = std::min(stride - x, int(w) - start);
                std::memcpy(pixels.data() + size_t(y) * stride + x, row + start, size_t(length) * 4);
                x += length;
            }
        }
    } else {
        RECT clip{};
        if (!IntersectRect(&clip, &screen, &image)) return;
        WICRect region{clip.left - image.left, clip.top - image.top, width(clip), height(clip)};
        const size_t offset = size_t(clip.top - screen.top) * stride + (clip.left - screen.left);
        check_hresult(converter->CopyPixels(&region, stride * 4, UINT((pixels.size() - offset) * 4),
                                            reinterpret_cast<BYTE*>(pixels.data() + offset)));
    }
    // The source texture is opaque, including letterbox bars and transparent PNG areas.
    for (auto& pixel : pixels) {
        const unsigned alpha = 255 - (pixel >> 24);
        if (!alpha) continue;
        pixel |= 0xff000000u;
        for (unsigned shift = 0; shift < 24; shift += 8)
            pixel += ((((background >> shift) & 255) * alpha + 127) / 255) << shift;
    }
}

// Event handlers never touch the capture pool, D3D, or the Backdrop object.
// A late event holds only its own notification state, even during teardown.
struct Notification {
    HWND hwnd{};
    UINT message{};
    std::atomic_bool pending{}, closed{}, stopped{}, frameReady{};
    std::atomic_int compared{}; // 0 pending, 1 complete, -1 timeout
    void post() noexcept {
        if (!stopped && !pending.exchange(true) && !PostMessageW(hwnd, message, 0, 0))
            pending = false;
    }
};

// WGC can report our own Present as damage even when the excluded window
// does not appear in the pixels. Compare RGB in the affected lens footprint.
// The CPU learns only whether at least one pixel changed.
struct Difference {
    ComPtr<ID3D11DeviceContext3> context;
    ComPtr<ID3D11ComputeShader> shader;
    ComPtr<ID3D11Buffer> params;
    ComPtr<ID3D11Texture2D> snapshot, flag, readback;
    ComPtr<ID3D11ShaderResourceView> oldView;
    ComPtr<ID3D11UnorderedAccessView> result;
    UINT capacityX{}, capacityY{};
    HANDLE done{};
    PTP_WAIT wait{};
    bool pending{};

    ~Difference() {
        if (wait) {
            SetThreadpoolWait(wait, nullptr, nullptr);
            WaitForThreadpoolWaitCallbacks(wait, TRUE);
            CloseThreadpoolWait(wait);
        }
        if (done) CloseHandle(done);
    }

    static void CALLBACK onReady(PTP_CALLBACK_INSTANCE, void* data, PTP_WAIT, TP_WAIT_RESULT reason) {
        auto* signal = static_cast<Notification*>(data);
        signal->compared = reason == WAIT_OBJECT_0 ? 1 : -1;
        signal->post();
    }

    void prepare(ID3D11Device* device, ID3D11DeviceContext* ctx, Notification* signal) {
        static constexpr char source[] = R"(
            cbuffer Region : register(b0) { uint2 origin; uint2 extent; };
            Texture2D<float4> previous : register(t0);
            Texture2D<float4> current : register(t1);
            RWTexture2D<uint> different : register(u0);
            groupshared uint anyChanged;
            [numthreads(16,16,1)]
            void main(uint3 id : SV_DispatchThreadID, uint lane : SV_GroupIndex) {
                if (lane == 0) anyChanged = 0;
                GroupMemoryBarrierWithGroupSync();
                if (all(id.xy < extent)) {
                    float3 a = previous.Load(int3(id.xy, 0)).rgb;
                    float3 b = current.Load(int3(origin + id.xy, 0)).rgb;
                    if (any(a != b)) InterlockedOr(anyChanged, 1u);
                }
                GroupMemoryBarrierWithGroupSync();
                if (lane == 0 && anyChanged != 0) InterlockedOr(different[uint2(0,0)], 1u);
            })";
        check_hresult(ctx->QueryInterface(IID_PPV_ARGS(&context)));
        ComPtr<ID3DBlob> bytecode;
        check_hresult(D3DCompile(source, sizeof(source)-1, nullptr, nullptr, nullptr, "main", "cs_5_0",
                                 D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &bytecode, nullptr));
        check_hresult(device->CreateComputeShader(bytecode->GetBufferPointer(), bytecode->GetBufferSize(),
                                                  nullptr, &shader));
        D3D11_BUFFER_DESC buffer{};
        buffer.ByteWidth = 16;
        buffer.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        check_hresult(device->CreateBuffer(&buffer, nullptr, &params));
        D3D11_TEXTURE2D_DESC d{};
        d.Width = d.Height = d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
        d.Format = DXGI_FORMAT_R32_UINT;
        d.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
        check_hresult(device->CreateTexture2D(&d, nullptr, &flag));
        check_hresult(device->CreateUnorderedAccessView(flag.Get(), nullptr, &result));
        d.BindFlags = 0;
        d.Usage = D3D11_USAGE_STAGING;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        check_hresult(device->CreateTexture2D(&d, nullptr, &readback));
        done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        winrt::check_bool(done != nullptr);
        wait = CreateThreadpoolWait(onReady, signal, nullptr);
        winrt::check_bool(wait != nullptr);
    }

    void save(ID3D11Device* device, ID3D11Texture2D* image, RECT region) {
        const UINT w = width(region), h = height(region);
        if (w > capacityX || h > capacityY) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width = capacityX = std::max(capacityX, (w + 63) & ~63u);
            d.Height = capacityY = std::max(capacityY, (h + 63) & ~63u);
            d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
            d.Format = pixelFormat;
            d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            check_hresult(device->CreateTexture2D(&d, nullptr, snapshot.ReleaseAndGetAddressOf()));
            check_hresult(device->CreateShaderResourceView(snapshot.Get(), nullptr, oldView.ReleaseAndGetAddressOf()));
        }
        const D3D11_BOX box{UINT(region.left), UINT(region.top), 0, UINT(region.right), UINT(region.bottom), 1};
        context->CopySubresourceRegion(snapshot.Get(), 0, 0, 0, 0, image, 0, &box);
    }

    void submit(ID3D11ShaderResourceView* updated, RECT region) {
        const UINT limits[]{UINT(region.left), UINT(region.top), UINT(width(region)), UINT(height(region))};
        const UINT zero[4]{};
        context->ClearUnorderedAccessViewUint(result.Get(), zero);
        context->UpdateSubresource(params.Get(), 0, nullptr, limits, 0, 0);
        context->CSSetShader(shader.Get(), nullptr, 0);
        context->CSSetConstantBuffers(0, 1, params.GetAddressOf());
        ID3D11ShaderResourceView* inputs[]{oldView.Get(), updated};
        context->CSSetShaderResources(0, 2, inputs);
        context->CSSetUnorderedAccessViews(0, 1, result.GetAddressOf(), nullptr);
        context->Dispatch((limits[2] + 15) / 16, (limits[3] + 15) / 16, 1);
        ID3D11UnorderedAccessView* empty{};
        ID3D11Buffer* noParams{};
        inputs[0] = inputs[1] = nullptr;
        context->CSSetUnorderedAccessViews(0, 1, &empty, nullptr);
        context->CSSetShaderResources(0, 2, inputs);
        context->CSSetConstantBuffers(0, 1, &noParams);
        context->CSSetShader(nullptr, nullptr, 0);
        context->CopyResource(readback.Get(), flag.Get());
        pending = true;
        const LARGE_INTEGER timeout{.QuadPart = -20'000'000LL};
        FILETIME due{timeout.LowPart, DWORD(timeout.HighPart)};
        SetThreadpoolWait(wait, done, &due);
        context->Flush1(D3D11_CONTEXT_TYPE_ALL, done);
    }

    bool changed() {
        pending = false;
        D3D11_MAPPED_SUBRESOURCE mapped{};
        const auto hr = context->Map(readback.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
        if (hr == DXGI_ERROR_WAS_STILL_DRAWING) return true;
        check_hresult(hr);
        const bool yes = *static_cast<const UINT*>(mapped.pData) != 0;
        context->Unmap(readback.Get(), 0);
        return yes;
    }
};
} // namespace

struct Backdrop::Capture {
    std::shared_ptr<Notification> signal = std::make_shared<Notification>();
    Difference difference;
    ComPtr<ID3D11DeviceContext> immediate;
    bool mipsDirty{};
    HMONITOR monitor{};
    DWORD previousAffinity = WDA_NONE;
    bool changedAffinity{};
    GraphicsCaptureItem item{nullptr};
    Direct3D11CaptureFramePool pool{nullptr};
    GraphicsCaptureSession session{nullptr};
    GraphicsCaptureItem::Closed_revoker closed;
    Direct3D11CaptureFramePool::FrameArrived_revoker arrived;

    ~Capture() {
        signal->stopped = true;
        arrived.revoke();
        closed.revoke();
        try { if (session) session.Close(); } catch (...) {}
        try { if (pool) pool.Close(); } catch (...) {}
        if (changedAffinity) SetWindowDisplayAffinity(signal->hwnd, previousAffinity);
    }
};

Backdrop::Backdrop() = default;
Backdrop::~Backdrop() { stop(); }

bool Backdrop::lightBehind(RECT card,bool previous) const noexcept {
    if(!view_ || capture_ || IsRectEmpty(&bounds_))return false;
    auto col=[&](LONG x){return std::clamp(int((x-bounds_.left)*columns/width(bounds_)),0,columns-1);};
    auto row=[&](LONG y){return std::clamp(int((y-bounds_.top)*rows/height(bounds_)),0,rows-1);};
    int bright=0,count=0;
    // Hysteresis avoids flipping the text on every pixel of a slow drag.
    for(int y=row(card.top);y<=row(card.bottom);y++)for(int x=col(card.left);x<=col(card.right);x++){
        bright+=luma_[y*columns+x]>=136;
        ++count;
    }
    return bright*100>count*(previous?42:58);
}

ID3D11ShaderResourceView* Backdrop::view() const noexcept {
    if (capture_ && capture_->mipsDirty && view_) {
        capture_->immediate->GenerateMips(view_.Get());
        capture_->mipsDirty = false;
    }
    return view_.Get();
}

void Backdrop::stop() noexcept {
    auto old = std::move(capture_);
    uploaded_ = false;
    frameSource_ = nullptr;
    fingerprint_ = {};
    view_.Reset();
    image_.Reset();
    bounds_ = {};
    status_.clear();
}

void Backdrop::allocate(ID3D11Device* device) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width(bounds_);
    desc.Height = height(bounds_);
    desc.ArraySize = 1;
    desc.Format = pixelFormat;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    check_hresult(device->CreateTexture2D(&desc, nullptr, &image_));
    check_hresult(device->CreateShaderResourceView(image_.Get(), nullptr, &view_));
}

HWND Backdrop::wallpaperWindow(HMONITOR monitor) {
    HWND desktop=GetShellWindow();
    if(!desktop)return nullptr;
    HWND worker=nullptr;
    while((worker=FindWindowExW(desktop,worker,L"WorkerW",nullptr))!=nullptr){
        HWND art=nullptr;
        while((art=FindWindowExW(worker,art,L"WPEDesktopDX11Window",nullptr))!=nullptr){
            if(IsWindowVisible(art)&&MonitorFromWindow(art,MONITOR_DEFAULTTONULL)==monitor)return art;
        }
    }
    return nullptr;
}

namespace {
// Only ask Explorer to print its dedicated wallpaper child. The desktop
// icon view is a sibling. Reject any ambiguous tree or coordinate mapping,
// and never fall back to a screen DC or a capture session here.
bool isolatedLayer(HWND worker, HWND art, RECT screen){
    HWND shell=GetShellWindow();
    if(!art||!worker||!shell||GetParent(art)!=worker||GetParent(worker)!=shell || GetWindow(worker,GW_CHILD)!=art ||
       GetWindow(art,GW_HWNDNEXT)||GetWindow(art,GW_CHILD))return false;
    wchar_t name[64]{};
    if(!GetClassNameW(worker,name,64)||lstrcmpiW(name,L"WorkerW")||
       !GetClassNameW(art,name,64)||lstrcmpiW(name,L"WPEDesktopDX11Window")||!IsWindowVisible(art))return false;
    DWORD own{},shellPid{};
    GetWindowThreadProcessId(worker,&own);GetWindowThreadProcessId(shell,&shellPid);
    if(!own||own!=shellPid)return false;
    RECT pane{},layer{};
    return GetWindowRect(worker,&pane)&&GetWindowRect(art,&layer)&&
           EqualRect(&screen,&pane)&&EqualRect(&screen,&layer);
}

// Inspect every pixel, including small changes between luminance samples.
// Only static wallpaper uses this path. Live changes come from the worker.
std::array<std::uint64_t,2> fingerprint(const Pixel* pixels,size_t count){
    using Word=std::uint64_t;
    auto mix=[](Word hash,Word data){
        return std::rotl((hash^data)*0x9e3779b185ebca87ull,31)*0xc2b2ae3d27d4eb4full;
    };
    Word a=0x165667b19e3779f9ull,b=0x85ebca77c2b2ae63ull;
    size_t i=0;
    for(;i+4<=count;i+=4){
        Word words[2];
        std::memcpy(words,pixels+i,sizeof words);
        a=mix(a,words[0]);b=mix(b,words[1]);
    }
    for(;i<count;++i)a=mix(a,pixels[i]);
    return {a,b};
}
} // namespace

WallpaperFrame::~WallpaperFrame() { release(); }

void WallpaperFrame::release() noexcept {
    if (dc_) {
        if (prior_ && prior_ != HGDI_ERROR) SelectObject(dc_, prior_);
        DeleteDC(dc_);
    }
    if (bitmap_) DeleteObject(bitmap_);
    dc_ = nullptr;
    bitmap_ = nullptr;
    prior_ = nullptr;
    bits_ = nullptr;
    bounds_ = {};
    source_ = nullptr;
}

bool WallpaperFrame::prepare(RECT screen) noexcept {
    if (bits_ && width(screen) == width(bounds_) && height(screen) == height(bounds_)) {
        bounds_ = screen;
        return true;
    }
    release();
    dc_ = CreateCompatibleDC(nullptr);
    if (!dc_) return false;
    BITMAPINFO info{};
    auto& b=info.bmiHeader;
    b.biSize=sizeof(b);b.biWidth=width(screen);b.biHeight=-height(screen);
    b.biPlanes=1;b.biBitCount=32;b.biCompression=BI_RGB;
    void* data{};
    bitmap_ = CreateDIBSection(dc_, &info, DIB_RGB_COLORS, &data, nullptr, 0);
    if (bitmap_ && data) prior_ = SelectObject(dc_, bitmap_);
    if (!prior_ || prior_ == HGDI_ERROR) {
        release();
        return false;
    }
    bounds_ = screen;
    bits_ = static_cast<Pixel*>(data);
    return true;
}

bool WallpaperFrame::read(HMONITOR monitor) noexcept {
    source_ = nullptr;
    MONITORINFO info{sizeof(info)};
    if (!monitor || !GetMonitorInfoW(monitor, &info) || IsRectEmpty(&info.rcMonitor)) return false;
    return readLayer(Backdrop::wallpaperWindow(monitor), info.rcMonitor);
}

bool WallpaperFrame::readLayer(HWND art, RECT screen) noexcept {
    source_ = nullptr;
    if (!art || !prepare(screen)) return false;
    const auto count = size_t(width(screen)) * height(screen);
    // Some hosts return success without painting during scene transitions.
    // Never interpret pixels from the previous use of this DIB as a new frame.
    std::memset(bits_, 0, count * sizeof(Pixel));
    HWND worker = GetParent(art);
    if (!isolatedLayer(worker, art, screen) || IsHungAppWindow(worker)) return false;
    const BOOL printed = PrintWindow(worker, dc_, PW_CLIENTONLY | PW_RENDERFULLCONTENT);
    if (!GdiFlush() || !printed || !isolatedLayer(worker, art, screen)) return false;
    if (std::none_of(bits_, bits_ + count, [](Pixel p){return (p & 0x00ffffffu) != 0;})) return false;
    std::transform(bits_, bits_ + count, bits_, [](Pixel p){return p | 0xff000000u;});
    source_ = art;
    return true;
}

void Backdrop::prepareWallpaper(ID3D11Device* device, RECT screen) {
    if (!device) winrt::throw_hresult(E_POINTER);
    if (IsRectEmpty(&screen)) winrt::throw_hresult(E_INVALIDARG);
    if (capture_) stop();
    if (image_) {
        ComPtr<ID3D11Device> previous;
        image_->GetDevice(&previous);
        if (previous.Get() != device || width(screen) != width(bounds_) ||
            height(screen) != height(bounds_)) stop();
    }
    bounds_ = screen;
    uploaded_ = false;
}

// Sample only cells backed by pixels just submitted to the GPU. A partial
// update must not make text react to changes outside the uploaded rectangle.
void Backdrop::updateLight(const Pixel* pixels, RECT local) {
    const int w = width(bounds_), h = height(bounds_);
    const int x0 = local.left * columns / w, x1 = (local.right * columns + w - 1) / w;
    const int y0 = local.top * rows / h, y1 = (local.bottom * rows + h - 1) / h;
    for (int y = y0; y < y1; ++y) {
        const int py = (2*y+1)*h/(rows*2);
        if (py < local.top || py >= local.bottom) continue;
        for (int x = x0; x < x1; ++x) {
            const int px = (2*x+1)*w/(columns*2);
            if (px < local.left || px >= local.right) continue;
            const auto p = pixels[size_t(py)*w+px];
            luma_[y*columns+x]=static_cast<unsigned char>(((p&255)*19+((p>>8)&255)*183+((p>>16)&255)*54)>>8);
        }
    }
}

bool Backdrop::applyWallpaperFrame(ID3D11Device* device, const WallpaperFrame& frame,
                                   std::span<const RECT> changes) {
    try {
        const auto screen = frame.bounds();
        const auto* pixels = frame.pixels();
        if (!pixels || !frame.source()) winrt::throw_hresult(E_INVALIDARG);
        const bool moved = !EqualRect(&bounds_, &screen);
        prepareWallpaper(device, screen);
        const bool full = !image_ || moved || frameSource_ != frame.source();
        if (!image_) allocate(device);
        const UINT stride = UINT(width(screen));
        ComPtr<ID3D11DeviceContext> context;
        device->GetImmediateContext(&context);
        auto submit = [&](RECT rect) {
            RECT local{};
            if (!IntersectRect(&local, &rect, &screen)) return;
            OffsetRect(&local, -screen.left, -screen.top);
            const D3D11_BOX box{UINT(local.left), UINT(local.top), 0,
                                UINT(local.right), UINT(local.bottom), 1};
            const auto* first = pixels + size_t(local.top) * stride + local.left;
            context->UpdateSubresource(image_.Get(), 0, &box, first, stride * UINT(sizeof(Pixel)), 0);
            updateLight(pixels, local);
            uploaded_ = true;
        };
        if (full) submit(screen);
        else for (const RECT& rect : changes) submit(rect);
        if (uploaded_) context->GenerateMips(view_.Get());
        check_hresult(device->GetDeviceRemovedReason());
        fingerprint_ = {};
        frameSource_ = frame.source();
        status_ = L"Wallpaper Engine · 壁纸层";
        return true;
    } catch (...) {
        const HRESULT hr = winrt::to_hresult();
        stop();
        status_ = failure(L"无法更新此屏壁纸", hr);
        return false;
    }
}

bool Backdrop::wallpaper(ID3D11Device* device, HMONITOR monitor, bool wallpaperLayer) {
    try {
        prepareWallpaper(device, displayRect(monitor));
        const auto art=wallpaperLayer ? wallpaperWindow(monitor) : nullptr;
        const auto count = size_t(width(bounds_)) * height(bounds_);
        WallpaperFrame frame;
        std::vector<Pixel> decoded;
        if(art){
            if(!frame.readLayer(art,bounds_))winrt::throw_hresult(E_FAIL);
            status_=L"Wallpaper Engine · 壁纸静帧";
        }else{
            ComPtr<IDesktopWallpaper> shell;
            check_hresult(CoCreateInstance(CLSID_DesktopWallpaper, nullptr, CLSCTX_ALL,
                                           IID_PPV_ARGS(&shell)));
            const auto file = wallpaperPath(shell.Get(), bounds_);
            COLORREF color{};
            check_hresult(shell->GetBackgroundColor(&color));
            const Pixel bg = 0xff000000u | RGB(GetBValue(color), GetGValue(color), GetRValue(color));
            decoded.assign(count,bg);
            bool systemCopy = false;
            if (!file.empty()) {
                DESKTOP_WALLPAPER_POSITION mode{};
                check_hresult(shell->GetPosition(&mode));
                try {
                    drawWallpaper(file, mode, bounds_, decoded);
                } catch (const winrt::hresult_error& error) {
                    // The shell can keep the original photo path after the file
                    // was moved. SPI identifies the current desktop copy, but has
                    // no monitor parameter, so never use it to guess another screen.
                    const HRESULT hr = error.code();
                    wchar_t current[MAX_PATH + 1]{};
                    if ((hr != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) &&
                         hr != HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND)) ||
                        GetSystemMetrics(SM_CMONITORS) != 1 ||
                        !SystemParametersInfoW(SPI_GETDESKWALLPAPER, ARRAYSIZE(current), current, 0) ||
                        !*current || _wcsicmp(file.c_str(), current) == 0) throw;
                    drawWallpaper(current, mode, bounds_, decoded);
                    systemCopy = true;
                }
            }
            status_ = file.empty() ? L"系统纯色背景" :
                      systemCopy ? L"系统壁纸 · 当前副本" : L"系统壁纸 · 静态";
        }
        const Pixel* pixels = art ? frame.pixels() : decoded.data();
        const auto stamp = fingerprint(pixels,count);
        if (image_ && !frameSource_ && fingerprint_ == stamp) return true;
        updateLight(pixels, {0,0,width(bounds_),height(bounds_)});
        if (!image_) allocate(device);
        ComPtr<ID3D11DeviceContext> context;
        device->GetImmediateContext(&context);
        // Keep this single large upload out of the driver's reusable update
        // buffers. Drop the CPU-accessible source after scheduling the copy.
        D3D11_TEXTURE2D_DESC source{};
        image_->GetDesc(&source);
        source.MipLevels = 1;
        source.BindFlags = source.MiscFlags = 0;
        source.Usage = D3D11_USAGE_STAGING;
        source.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        D3D11_SUBRESOURCE_DATA data{pixels, UINT(width(bounds_) * 4), 0};
        ComPtr<ID3D11Texture2D> upload;
        check_hresult(device->CreateTexture2D(&source, &data, &upload));
        context->CopySubresourceRegion(image_.Get(), 0, 0, 0, 0, upload.Get(), 0, nullptr);
        upload.Reset();
        context->GenerateMips(view_.Get());
        check_hresult(device->GetDeviceRemovedReason());
        fingerprint_ = stamp;
        frameSource_ = nullptr;
        uploaded_ = true;
        return true;
    } catch (...) {
        const HRESULT hr = winrt::to_hresult();
        stop();
        status_ = failure(L"无法读取此屏壁纸", hr);
        return false;
    }
}

bool Backdrop::start(ID3D11Device* device, HWND hwnd, HMONITOR monitor, UINT frameMessage) {
    stop();
    const wchar_t* stage = L"屏幕采集不可用";
    try {
        if (!device || !hwnd || !frameMessage) winrt::throw_hresult(E_INVALIDARG);
        bounds_ = displayRect(monitor);
        if (!GraphicsCaptureSession::IsSupported()) winrt::throw_hresult(E_NOTIMPL);
        auto active = std::make_unique<Capture>();
        device->GetImmediateContext(&active->immediate);
        active->monitor = monitor;
        active->signal->hwnd = hwnd;
        active->signal->message = frameMessage;
        stage = L"无法排除实验窗口，已拒绝采集";
        // GetWindowDisplayAffinity may fail for non-layered HWNDs. This app
        // owns its top-level window and uses WDA_NONE outside capture.
        DWORD previous{};
        if (GetWindowDisplayAffinity(hwnd, &previous)) active->previousAffinity = previous;
        winrt::check_bool(SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE));
        active->changedAffinity = true;
        DWORD current{};
        if (GetWindowDisplayAffinity(hwnd, &current) && current != WDA_EXCLUDEFROMCAPTURE)
            winrt::throw_hresult(E_ACCESSDENIED);

        stage = L"无法启动此屏采集";
        const auto factory = winrt::get_activation_factory<GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
        check_hresult(factory->CreateForMonitor(monitor, winrt::guid_of<GraphicsCaptureItem>(),
                                              winrt::put_abi(active->item)));
        const auto size = active->item.Size();
        if (size.Width != width(bounds_) || size.Height != height(bounds_))
            winrt::throw_hresult(E_BOUNDS);
        ComPtr<IDXGIDevice> dxgi;
        check_hresult(device->QueryInterface(IID_PPV_ARGS(&dxgi)));
        winrt::com_ptr<::IInspectable> wrapped;
        check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.Get(), wrapped.put()));
        active->pool = Direct3D11CaptureFramePool::CreateFreeThreaded(
            wrapped.as<directx::Direct3D11::IDirect3DDevice>(), directx::DirectXPixelFormat::B8G8R8A8UIntNormalized,
            poolSize, size);
        active->session = active->pool.CreateCaptureSession(active->item);
        active->session.IsCursorCaptureEnabled(false);
        if (auto paced = active->session.try_as<IGraphicsCaptureSession5>()) {
            // The source cadence is independent of the interaction frame rate.
            try { paced.MinUpdateInterval(std::chrono::microseconds(33'333)); }
            catch (const winrt::hresult_error&) { /* Optional OS pacing hint. */ }
        }
        active->closed = active->item.Closed(winrt::auto_revoke,
            [signal = active->signal](auto const&, auto const&) noexcept {
                signal->closed = true;
                signal->post();
            });
        active->arrived = active->pool.FrameArrived(winrt::auto_revoke,
            [signal = active->signal](auto const&, auto const&) noexcept {
                signal->frameReady = true;
                signal->post();
            });
        active->session.StartCapture();
        capture_ = std::move(active);
        status_ = L"正在采集整屏 · 等待首帧";
        return true;
    } catch (...) {
        const HRESULT hr = winrt::to_hresult();
        stop();
        status_ = failure(stage, hr);
        return false;
    }
}

bool Backdrop::poll(ID3D11Device* device, ID3D11DeviceContext* context) {
    if (!capture_) return false;
    try {
        auto& active = *capture_;
        active.signal->pending = false;
        if (active.signal->closed) {
            stop();
            status_ = L"系统已关闭采集";
            return true;
        }
        if (!device || !context) winrt::throw_hresult(E_POINTER);
        const auto rect = displayRect(active.monitor);
        if (!EqualRect(&bounds_, &rect)) winrt::throw_hresult(E_BOUNDS);

        auto& difference = active.difference;
        if (difference.pending) {
            const int ready = active.signal->compared.exchange(0);
            if (!ready) return false;
            if (ready < 0) winrt::throw_hresult(DXGI_ERROR_DEVICE_HUNG);
            // A second frame may have arrived while the GPU read the first.
            // Its notification was coalesced, so schedule one more drain.
            if (active.signal->frameReady) active.signal->post();
            return difference.changed();
        }
        active.signal->frameReady = false;
        auto frame = active.pool.TryGetNextFrame();
        if (!frame) return false;
        // Drain at most the pool depth. A skipped frame invalidates incremental copies.
        bool fullCopy = !image_;
        for (int i = 1; i < poolSize; ++i) {
            auto next = active.pool.TryGetNextFrame();
            if (!next) break;
            frame.Close();
            frame = std::move(next);
            fullCopy = true;
        }
        const auto size = frame.ContentSize();
        if (size.Width != width(bounds_) || size.Height != height(bounds_))
            winrt::throw_hresult(E_BOUNDS);
        ComPtr<ID3D11Texture2D> source;
        check_hresult(frame.Surface().as<SurfaceAccess>()->GetInterface(IID_PPV_ARGS(&source)));
        D3D11_TEXTURE2D_DESC desc{};
        source->GetDesc(&desc);
        if (desc.Width != UINT(size.Width) || desc.Height != UINT(size.Height) || desc.Format != pixelFormat)
            winrt::throw_hresult(E_BOUNDS);
        const bool first = !image_;
        if (first) allocate(device);

        // Update all dirty base-level pixels even outside the current lens, so
        // moving it never needs to wait for another frame to sample that area.
        const RECT screen{0, 0, size.Width, size.Height};
        RECT watch = screen;
        RECT window{};
        if (GetWindowRect(active.signal->hwnd, &window)) {
            OffsetRect(&window, -bounds_.left, -bounds_.top);
            const int pad = std::max(width(window), height(window) * 3);
            InflateRect(&window, pad, pad);
            IntersectRect(&watch, &window, &screen);
        }
        RECT compare{};
        std::array<D3D11_BOX, 32> boxes{};
        size_t count = 0;
        const auto metadata = frame.try_as<IDirect3D11CaptureFrame2>();
        if (!fullCopy && metadata && metadata.DirtyRegionMode() == GraphicsCaptureDirtyRegionMode::ReportOnly) {
            const auto dirty = metadata.DirtyRegions();
            if (dirty && dirty.Size() <= boxes.size()) {
                if (!dirty.Size()) {
                    frame.Close();
                    return false;
                }
                for (const auto region : dirty) {
                    const RECT changed{region.X, region.Y, region.X + region.Width, region.Y + region.Height};
                    if (changed.left < 0 || changed.top < 0 || changed.right > size.Width ||
                        changed.bottom > size.Height || IsRectEmpty(&changed)) {
                        fullCopy = true;
                        break;
                    }
                    RECT overlap{};
                    if (IntersectRect(&overlap, &changed, &watch)) UnionRect(&compare, &compare, &overlap);
                    boxes[count++] = {UINT(changed.left), UINT(changed.top), 0,
                                      UINT(changed.right), UINT(changed.bottom), 1};
                }
            } else fullCopy = true;
        } else fullCopy = true;
        if (fullCopy) compare = watch;
        const bool examine = !first && !IsRectEmpty(&compare);
        if (examine) {
            if (!difference.wait) difference.prepare(device, context, active.signal.get());
            difference.save(device, image_.Get(), compare);
        }
        if (fullCopy) {
            context->CopySubresourceRegion(image_.Get(), 0, 0, 0, 0, source.Get(), 0, nullptr);
        } else {
            for (size_t i = 0; i < count; ++i) {
                const auto& box = boxes[i];
                context->CopySubresourceRegion(image_.Get(), 0, box.left, box.top, 0, source.Get(), 0, &box);
            }
        }
        source.Reset();
        frame.Close();
        active.mipsDirty = true;
        if (examine) difference.submit(view_.Get(), compare);
        check_hresult(device->GetDeviceRemovedReason());
        if (first) status_ = L"实时整屏 · SDR";
        return first;
    } catch (...) {
        const HRESULT hr = winrt::to_hresult();
        stop();
        status_ = failure(L"采集中断，请重新启用", hr);
        return true;
    }
}
} // namespace luma

#pragma once
#include "Surface.h"
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include <dcomp.h>
#include <wrl/client.h>
#include <array>
#include <memory>
#include <string>
struct ID2D1Factory1;
struct ID2D1DeviceContext;
namespace luma {
using Microsoft::WRL::ComPtr;
void check(HRESULT hr);
struct Frame {
    float width,height,cx,cy;
    float w,h,radius,pressure;
    float tx,ty,hover,strength;
    float ior,thickness,sag,roughness;
    float lightX,lightY,reflection,dispersion;
    float u,v,sx,sy;
    float tw,th,adaptive,view;
    float scene,fallback,lift,contact;
    float continuousCorner=0,highContrast=0,inkTone=0,spare2=0;
    // Drag and contact geometry in short sides of the glass, not pixels.
    float dragX=0,dragY=0,joinX=0,joinY=0;
    float joinCentre=0,joinHalf=0,joinReach=0,joinAmount=0;
    float rainTime=0,rainAmount=0,rainSeed=0,solarArc=0;
    float weatherKind=0,weatherStrength=0,weatherDay=1,weatherPad=0;
    // Short, fading segments of the pointer's path in local glass units.
    // Fixed capacity keeps the swap chain free of per-frame allocations.
    std::array<std::array<float,4>,12> wipes{};
    std::array<float,12> wipeWeights{};
};
static_assert(sizeof(Frame)==28*16);
struct Timing { unsigned frame; double gpuMs; };
class Renderer {
public:
    // A null window selects a private offscreen target, with no swap chain.
    explicit Renderer(HWND window,bool warp=false,Renderer* shared=nullptr);
    ~Renderer();
    Renderer(const Renderer&)=delete;
    Renderer& operator=(const Renderer&)=delete;
    ID3D11Device* device() const { return dev.Get(); }
    ID3D11DeviceContext* context() const { return ctx.Get(); }
    const std::wstring& adapter() const { return name; }
    LUID luid{};
    HANDLE ready() const {return waitable;}
    void resize(unsigned width,unsigned height);
    void draw(Frame f,Shape shape,ID3D11ShaderResourceView* source);
    // Optional final 2D pass on the same premultiplied back buffer.
    ID2D1DeviceContext* foreground(ID2D1Factory1* factory);
    void present();
    bool statistics(DXGI_FRAME_STATISTICS& s) const {return chain && chain->GetFrameStatistics(&s)==S_OK;}
    // Lab-generated sources only. Desktop sources are never read back.
    std::vector<uint32_t> labPixels();
    // Offscreen only. Always redraw from the supplied opaque local image
    // before copying pixels back. No background SRV or HWND is accepted.
    void localScene(Frame frame, Shape shape, const std::vector<uint32_t>& bgra,
                    std::vector<uint32_t>& out);
    uint64_t videoBytes(DXGI_MEMORY_SEGMENT_GROUP segment) const;
    void profile();
    std::vector<Timing> times;
    unsigned frames=0, uploads=0;
private:
    struct Mesh {
        Shape shape{};
        ComPtr<ID3D11Buffer> verts,indices;
        unsigned count=0;
        bool matches(Shape s) const {
            return shape.width==s.width && shape.height==s.height &&
                   shape.radius==s.radius && shape.continuous==s.continuous;
        }
    };
    struct DeviceResources;
    std::shared_ptr<DeviceResources> resources;
    void initDevice(bool warp);
    Mesh meshFor(Shape shape);
    Mesh mesh;
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGIAdapter3> gpu;
    ComPtr<IDXGISwapChain2> chain;
    ComPtr<IDCompositionDevice> compositor;
    ComPtr<IDCompositionTarget> target;
    ComPtr<IDCompositionVisual> root;
    ComPtr<ID3D11Texture2D> buffer,staging;
    ComPtr<ID3D11Texture2D> pattern;
    ComPtr<ID3D11ShaderResourceView> patternView;
    std::vector<uint32_t> patternPixels;
    void readScene(std::vector<uint32_t>& result);
    ComPtr<ID3D11RenderTargetView> output;
    ComPtr<ID2D1DeviceContext> overlay;
    ComPtr<ID3D11ShaderResourceView> meter;
    ComPtr<ID3D11UnorderedAccessView> meterOut;
    ComPtr<ID3D11Buffer> params;
    struct Query {ComPtr<ID3D11Query> start,end,clock; unsigned id=0;};
    std::array<Query,12> queries{};
    Query* beginTiming();
    std::wstring name;
    unsigned w=0,h=0;
    bool canExport=false;
    HANDLE waitable=nullptr;
};
}

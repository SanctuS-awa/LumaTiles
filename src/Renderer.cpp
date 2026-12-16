#include "Renderer.h"
#include <d2d1_1.h>
#include <stdexcept>
#include <cstdio>
#include <utility>
#include "QuadVS.inc"
#include "SurfaceVS.inc"
#include "MeterCS.inc"
#include "GlassPS.inc"
#include "BackdropPS.inc"
namespace luma {
void check(HRESULT hr){
    if(FAILED(hr)){ char text[48]; sprintf_s(text,"Graphics error 0x%08X",unsigned(hr)); throw std::runtime_error(text); }
}

// Accessed on the immediate context's thread. A new device starts with
// its own pipeline and empty mesh cache, including after device loss.
struct Renderer::DeviceResources {
    ComPtr<IDXGIFactory6> factory;
    ComPtr<ID3D11VertexShader> quad,surface;
    ComPtr<ID3D11PixelShader> base,glass;
    ComPtr<ID3D11ComputeShader> reduce;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11RasterizerState> raster;
    std::array<Mesh,2> cards;
    void prepare(ID3D11Device* dev);
};

void Renderer::DeviceResources::prepare(ID3D11Device* dev){
    check(dev->CreateVertexShader(QuadVSCode,sizeof QuadVSCode,nullptr,&quad));
    check(dev->CreateVertexShader(SurfaceVSCode,sizeof SurfaceVSCode,nullptr,&surface));
    check(dev->CreateComputeShader(MeterCSCode,sizeof MeterCSCode,nullptr,&reduce));
    check(dev->CreatePixelShader(BackdropPSCode,sizeof BackdropPSCode,nullptr,&base));
    check(dev->CreatePixelShader(GlassPSCode,sizeof GlassPSCode,nullptr,&glass));
    D3D11_INPUT_ELEMENT_DESC input[]={
        {"POSITION",0,DXGI_FORMAT_R32G32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32B32_FLOAT,0,8,D3D11_INPUT_PER_VERTEX_DATA,0}};
    check(dev->CreateInputLayout(input,2,SurfaceVSCode,sizeof SurfaceVSCode,&layout));
    D3D11_SAMPLER_DESC sample{};
    sample.AddressU=sample.AddressV=sample.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sample.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR; sample.MaxLOD=D3D11_FLOAT32_MAX;
    sample.ComparisonFunc=D3D11_COMPARISON_NEVER;
    check(dev->CreateSamplerState(&sample,&sampler));
    D3D11_BLEND_DESC mix{};
    mix.RenderTarget[0]={TRUE,D3D11_BLEND_ONE,D3D11_BLEND_INV_SRC_ALPHA,D3D11_BLEND_OP_ADD,
        D3D11_BLEND_ONE,D3D11_BLEND_INV_SRC_ALPHA,D3D11_BLEND_OP_ADD,D3D11_COLOR_WRITE_ENABLE_ALL};
    check(dev->CreateBlendState(&mix,&blend));
    D3D11_RASTERIZER_DESC rasterDesc{};
    rasterDesc.FillMode=D3D11_FILL_SOLID; rasterDesc.CullMode=D3D11_CULL_NONE; rasterDesc.DepthClipEnable=TRUE;
    check(dev->CreateRasterizerState(&rasterDesc,&raster));
}
void Renderer::initDevice(bool warp){
    resources=std::make_shared<DeviceResources>();
    auto& factory=resources->factory;
    check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    D3D_FEATURE_LEVEL fl=D3D_FEATURE_LEVEL_11_0;
    auto create=[&](IDXGIAdapter* a,D3D_DRIVER_TYPE driver){
        return D3D11CreateDevice(a,driver,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,&fl,1,
            D3D11_SDK_VERSION,dev.ReleaseAndGetAddressOf(),nullptr,ctx.ReleaseAndGetAddressOf());
    };
    if(!warp){
        for(UINT i=0;;i++){
            ComPtr<IDXGIAdapter1> a;
            if(FAILED(factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_MINIMUM_POWER,IID_PPV_ARGS(&a)))) break;
            DXGI_ADAPTER_DESC1 info{}; a->GetDesc1(&info);
            if(!(info.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) && SUCCEEDED(create(a.Get(),D3D_DRIVER_TYPE_UNKNOWN))) break;
        }
    }
    if(!dev) check(create(nullptr,D3D_DRIVER_TYPE_WARP));
    ComPtr<IDXGIDevice> dx; check(dev.As(&dx));
    ComPtr<IDXGIAdapter> adapter; check(dx->GetAdapter(&adapter)); check(adapter.As(&gpu));
    DXGI_ADAPTER_DESC desc{}; check(gpu->GetDesc(&desc)); name=desc.Description; luid=desc.AdapterLuid;
    resources->prepare(dev.Get());
}

Renderer::Renderer(HWND window,bool warp,Renderer* shared){
    if(shared){
        dev=shared->dev; ctx=shared->ctx; gpu=shared->gpu;
        name=shared->name; luid=shared->luid;
        resources=shared->resources;
    }else initDevice(warp);
    if(window){
        DXGI_SWAP_CHAIN_DESC1 sc{};
        sc.Width=sc.Height=16; sc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        sc.SampleDesc.Count=1; sc.BufferCount=2; sc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sc.Scaling=DXGI_SCALING_STRETCH; sc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        sc.AlphaMode=DXGI_ALPHA_MODE_PREMULTIPLIED; sc.Flags=DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
        ComPtr<IDXGISwapChain1> initial;
        check(resources->factory->CreateSwapChainForComposition(dev.Get(),&sc,nullptr,&initial));
        check(initial.As(&chain)); check(chain->SetMaximumFrameLatency(1));
        ComPtr<IDXGIDevice> dx; check(dev.As(&dx));
        check(DCompositionCreateDevice(dx.Get(),IID_PPV_ARGS(&compositor)));
        check(compositor->CreateTargetForHwnd(window,TRUE,&target));
        check(compositor->CreateVisual(&root));
        check(root->SetContent(chain.Get())); check(target->SetRoot(root.Get()));
        check(compositor->Commit());
    }

    D3D11_BUFFER_DESC cb{}; cb.ByteWidth=sizeof(Frame); cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    check(dev->CreateBuffer(&cb,nullptr,&params));
    D3D11_TEXTURE2D_DESC m{};
    m.Width=m.Height=m.ArraySize=m.MipLevels=m.SampleDesc.Count=1;
    m.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
    m.BindFlags=D3D11_BIND_UNORDERED_ACCESS|D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> tex;
    check(dev->CreateTexture2D(&m,nullptr,&tex));
    check(dev->CreateShaderResourceView(tex.Get(),nullptr,&meter));
    check(dev->CreateUnorderedAccessView(tex.Get(),nullptr,&meterOut));
    if(chain){
        waitable=chain->GetFrameLatencyWaitableObject();
        if(!waitable) throw std::runtime_error("No DXGI frame signal");
    }
}

Renderer::~Renderer(){
    if(waitable) CloseHandle(waitable);
    if(overlay) overlay->SetTarget(nullptr);
    if(ctx && chain){ctx->ClearState();ctx->Flush();}
}
void Renderer::resize(unsigned width,unsigned height){
    if(width==w && height==h && output) return;
    canExport=false;
    if(overlay) overlay->SetTarget(nullptr);
    ctx->OMSetRenderTargets(0,nullptr,nullptr); buffer.Reset(); output.Reset(); staging.Reset();
    if(chain){
        check(chain->ResizeBuffers(0,width,height,DXGI_FORMAT_UNKNOWN,DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT));
        check(chain->GetBuffer(0,IID_PPV_ARGS(&buffer)));
    }else{
        patternView.Reset();
        pattern.Reset();
        patternPixels.clear();
        D3D11_TEXTURE2D_DESC d{};
        d.Width=width;d.Height=height;
        d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        d.BindFlags=D3D11_BIND_RENDER_TARGET;
        check(dev->CreateTexture2D(&d,nullptr,&buffer));
    }
    check(dev->CreateRenderTargetView(buffer.Get(),nullptr,&output));
    w=width;h=height;
}
ID2D1DeviceContext* Renderer::foreground(ID2D1Factory1* factory){
    if(!overlay){
        ComPtr<IDXGIDevice> dx; check(dev.As(&dx));
        ComPtr<ID2D1Device> d2; check(factory->CreateDevice(dx.Get(),&d2));
        check(d2->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&overlay));
        overlay->SetDpi(96,96); // Dock layout already uses physical pixels.
        overlay->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    }
    ComPtr<ID2D1Image> current;
    overlay->GetTarget(&current);
    if(!current){
        ComPtr<IDXGISurface> plane; check(buffer.As(&plane));
        ComPtr<ID2D1Bitmap1> bitmap;
        const D2D1_BITMAP_PROPERTIES1 props{
            {DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED},96,96,
            D2D1_BITMAP_OPTIONS_TARGET|D2D1_BITMAP_OPTIONS_CANNOT_DRAW,nullptr};
        check(overlay->CreateBitmapFromDxgiSurface(plane.Get(),props,&bitmap));
        overlay->SetTarget(bitmap.Get());
    }
    return overlay.Get();
}
uint64_t Renderer::videoBytes(DXGI_MEMORY_SEGMENT_GROUP group) const {
    DXGI_QUERY_VIDEO_MEMORY_INFO m{};
    return SUCCEEDED(gpu->QueryVideoMemoryInfo(0,group,&m)) ? m.CurrentUsage:0;
}
void Renderer::profile(){
    for(auto& q:queries){
        D3D11_QUERY_DESC d{D3D11_QUERY_TIMESTAMP,0};
        check(dev->CreateQuery(&d,&q.start)); check(dev->CreateQuery(&d,&q.end));
        d.Query=D3D11_QUERY_TIMESTAMP_DISJOINT;
        check(dev->CreateQuery(&d,&q.clock));
    }
}
Renderer::Query* Renderer::beginTiming(){
    auto& q=queries[frames%queries.size()];
    if(!q.clock) return nullptr;
    if(q.id){
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT d{};
        UINT64 a{},b{};
        auto readyQuery=[&](ID3D11Query* query,auto& value){
            return ctx->GetData(query,&value,sizeof(value),D3D11_ASYNC_GETDATA_DONOTFLUSH)==S_OK;
        };
        if(!readyQuery(q.clock.Get(),d)||!readyQuery(q.start.Get(),a)||!readyQuery(q.end.Get(),b))return nullptr;
        if(!d.Disjoint && d.Frequency && b>=a) times.push_back({q.id,1000.*double(b-a)/double(d.Frequency)});
    }
    q.id=frames+1;ctx->Begin(q.clock.Get());ctx->End(q.start.Get());
    return &q;
}
Renderer::Mesh Renderer::meshFor(Shape shape){
    // Square and wide cards share the same two solutions at every DPI.
    // Each window holds its own references, so eviction cannot invalidate a draw.
    auto& cards=resources->cards;
    if(shape.continuous)
        for(const auto& entry:cards)if(entry.matches(shape))return entry;
    Surface geometry(shape,shape.continuous?144:84);
    Mesh next;
    next.shape=shape;
    next.count=UINT(geometry.indices.size());
    auto upload=[&](const auto& data,UINT flags,ComPtr<ID3D11Buffer>& out){
        D3D11_BUFFER_DESC d{}; d.ByteWidth=UINT(data.size()*sizeof(data[0]));
        d.Usage=D3D11_USAGE_IMMUTABLE; d.BindFlags=flags;
        D3D11_SUBRESOURCE_DATA init{data.data(),0,0};
        check(dev->CreateBuffer(&d,&init,out.GetAddressOf()));
    };
    upload(geometry.vertices,D3D11_BIND_VERTEX_BUFFER,next.verts);
    upload(geometry.indices,D3D11_BIND_INDEX_BUFFER,next.indices);
    ++uploads;
    if(shape.continuous){
        cards[1]=std::move(cards[0]);
        cards[0]=next;
    }
    return next;
}
void Renderer::draw(Frame f,Shape shape,ID3D11ShaderResourceView* source){
    // Geometry alone selects the boundary. All surfaces share the optical path.
    f.continuousCorner=shape.continuous?1.f:0.f;
    if(!mesh.matches(shape))mesh=meshFor(shape);
    canExport=f.scene>0;
    Query* q=beginTiming();
    ctx->UpdateSubresource(params.Get(),0,nullptr,&f,0,0);
    ctx->VSSetConstantBuffers(0,1,params.GetAddressOf());
    ctx->PSSetConstantBuffers(0,1,params.GetAddressOf());
    ctx->CSSetConstantBuffers(0,1,params.GetAddressOf());
    ctx->CSSetShader(resources->reduce.Get(),nullptr,0);
    ctx->CSSetSamplers(0,1,resources->sampler.GetAddressOf());
    ctx->CSSetShaderResources(0,1,&source);
    ctx->CSSetUnorderedAccessViews(0,1,meterOut.GetAddressOf(),nullptr);
    ctx->Dispatch(1,1,1);
    ID3D11UnorderedAccessView* empty=nullptr; ctx->CSSetUnorderedAccessViews(0,1,&empty,nullptr);
    ID3D11ShaderResourceView* clear[2]={};
    ctx->CSSetShaderResources(0,1,clear);
    D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};
    ctx->RSSetState(resources->raster.Get()); ctx->RSSetViewports(1,&vp);
    ctx->OMSetRenderTargets(1,output.GetAddressOf(),nullptr);
    ctx->OMSetBlendState(nullptr,nullptr,~0u);
    ID3D11ShaderResourceView* textures[]={source,meter.Get()};
    ctx->PSSetShaderResources(0,2,textures);
    ctx->PSSetSamplers(0,1,resources->sampler.GetAddressOf());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->IASetInputLayout(nullptr);
    ctx->VSSetShader(resources->quad.Get(),nullptr,0);ctx->PSSetShader(resources->base.Get(),nullptr,0);
    ctx->Draw(3,0);
    ctx->OMSetBlendState(resources->blend.Get(),nullptr,~0u);
    ctx->IASetInputLayout(resources->layout.Get());
    UINT stride=sizeof(Vertex),offset=0;
    ctx->IASetVertexBuffers(0,1,mesh.verts.GetAddressOf(),&stride,&offset);
    ctx->IASetIndexBuffer(mesh.indices.Get(),DXGI_FORMAT_R32_UINT,0);
    ctx->VSSetShader(resources->surface.Get(),nullptr,0); ctx->PSSetShader(resources->glass.Get(),nullptr,0);
    ctx->DrawIndexed(mesh.count,0,0);
    ctx->PSSetShaderResources(0,2,clear);
    ctx->OMSetRenderTargets(0,nullptr,nullptr);
    if(q){ctx->End(q->end.Get());ctx->End(q->clock.Get());}
}
void Renderer::present(){
    if(!chain)throw std::logic_error("No presentation target");
    check(chain->Present(1,0));++frames;
}
std::vector<uint32_t> Renderer::labPixels(){
    if(!chain || !canExport) throw std::runtime_error("Desktop readback disabled");
    std::vector<uint32_t> result;
    readScene(result);
    return result;
}
void Renderer::localScene(Frame frame,Shape shape,const std::vector<uint32_t>& bgra,
                          std::vector<uint32_t>& out){
    // The offscreen fixture can exercise the solid fallback as well as a
    // supplied pattern. It can never read a desktop swap chain.
    if(chain || !output || frame.scene!=1.f || (frame.fallback!=0.f&&frame.fallback!=1.f) ||
       frame.width!=float(w) || frame.height!=float(h) || bgra.size()!=size_t(w)*h)
        throw std::invalid_argument("Invalid local glass scene");
    if(!patternView){
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;
        d.ArraySize=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        d.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;
        check(dev->CreateTexture2D(&d,nullptr,pattern.ReleaseAndGetAddressOf()));
        check(dev->CreateShaderResourceView(pattern.Get(),nullptr,&patternView));
    }
    if(patternPixels!=bgra){
        patternPixels=bgra;
        ctx->UpdateSubresource(pattern.Get(),0,nullptr,bgra.data(),w*4,0);
        ctx->GenerateMips(patternView.Get());
    }
    draw(frame,shape,patternView.Get());
    readScene(out);
}
void Renderer::readScene(std::vector<uint32_t>& result){
    if(!staging){
        D3D11_TEXTURE2D_DESC d{}; buffer->GetDesc(&d);
        d.BindFlags=d.MiscFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check(dev->CreateTexture2D(&d,nullptr,&staging));
    }
    result.resize(size_t(w)*h);
    ctx->CopyResource(staging.Get(),buffer.Get());
    D3D11_MAPPED_SUBRESOURCE map{};
    check(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&map));
    for(unsigned j=0;j<h;j++)
        memcpy(result.data()+size_t(j)*w,static_cast<char*>(map.pData)+size_t(j)*map.RowPitch,w*4);
    ctx->Unmap(staging.Get(),0);
}
}

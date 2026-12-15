// Optional GUI integration tests. No command line means no windows or capture.
#include "Backdrop.h"
#include "Edge.h"
#include "Renderer.h"
#include <d3dcompiler.h>
#include <dwmapi.h>
#include <roapi.h>
#include <algorithm>
#include <cwchar>
#include <fstream>
#include <stdexcept>

namespace {
using namespace luma;
constexpr UINT kFrame = WM_APP + 45;
constexpr int kWidth = 272, kHeight = 112;
constexpr wchar_t kClass[] = L"LumaDesktopProbe";
constexpr COLORREF kRed = RGB(190, 82, 62), kGreen = RGB(37, 171, 91);

void require(bool ok) {
    if (!ok) throw std::runtime_error("probe unavailable");
}

struct Probe {
    HWND owner{}, block{}, panel{};
    HWND foreground = GetForegroundWindow();
    HMONITOR monitor = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    RECT screen{};
    POINT center{};
    Edge edge;
    COLORREF background = RGB(54, 66, 77);
    bool wgc{}, frame{}, close{}, focusPreserved = true;
    ULONGLONG end = GetTickCount64() + 5000;

    static LRESULT CALLBACK proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            const auto create = reinterpret_cast<const CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        auto* p = reinterpret_cast<Probe*>(GetWindowLongPtrW(w, GWLP_USERDATA));
        if (p) {
            if (w == p->panel) {
                if (msg == kFrame) p->frame = true;
                if (!p->wgc) p->edge.message(msg, wp, lp);
            }
            if (msg == WM_CLOSE) { p->close = true; return 0; }
            if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
            if (msg == WM_PAINT) {
                PAINTSTRUCT paint{};
                HDC dc = BeginPaint(w, &paint);
                if (w != p->panel || !p->wgc) {
                    SetDCBrushColor(dc, w == p->panel ? RGB(158, 184, 193) : p->background);
                    FillRect(dc, &paint.rcPaint, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
                }
                EndPaint(w, &paint);
                return 0;
            }
        }
        return DefWindowProcW(w, msg, wp, lp);
    }
    void create(HINSTANCE instance, bool capture) {
        wgc = capture;
        MONITORINFO info{};
        info.cbSize = sizeof info;
        require(GetMonitorInfoW(monitor, &info));
        screen = info.rcMonitor;
        require(screen.right - screen.left >= 640 && screen.bottom - screen.top >= 480);
        center = {screen.left + (screen.right - screen.left) / 2,
                  screen.top + (screen.bottom - screen.top) / 2};
        WNDCLASSW wc{};
        wc.hInstance = instance;
        wc.lpszClassName = kClass;
        wc.lpfnWndProc = proc;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        require(RegisterClassW(&wc) != 0);
        // Keep the ordinary test window off the taskbar without making it a
        // tool window. It must be independent of the panel for Z order tests.
        owner = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP,
            0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
        require(owner != nullptr);
        block = CreateWindowExW(0, kClass, L"Luma QA", WS_POPUP,
            0, 0, 0, 0, owner, nullptr, instance, this);
        panel = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE |
            (capture ? WS_EX_NOREDIRECTIONBITMAP : 0), kClass, L"", WS_POPUP,
            0, 0, 0, 0, nullptr, nullptr, instance, this);
        require(block && panel);
    }
    ~Probe() {
        edge.stop();
        if (panel) DestroyWindow(panel);
        if (block) DestroyWindow(block);
        if (owner) DestroyWindow(owner);
    }
    void place(HWND window, int x, int y, int width, int height) {
        require(SetWindowPos(window, HWND_TOPMOST, x, y, width, height,
                             SWP_NOACTIVATE | SWP_SHOWWINDOW));
        InvalidateRect(window, nullptr, FALSE);
        UpdateWindow(window);
    }
    void showPanel() {
        place(panel, center.x - kWidth / 2, center.y - kHeight / 2, kWidth, kHeight);
    }
    void pump(ULONGLONG until) {
        while (!close) {
            MSG msg{};
            for (int i = 0; i < 32 && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE); ++i) {
                if (msg.message == WM_QUIT) { close = true; break; }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            focusPreserved &= GetForegroundWindow() == foreground;
            const auto now = GetTickCount64();
            require(!close && now < end);
            if (now >= until || frame) return;
            MsgWaitForMultipleObjectsEx(0, nullptr, DWORD(std::min(end, until) - now),
                                          QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        }
        require(false);
    }
};

bool testEdge(Probe& p, std::ofstream& log) {
    p.showPanel();
    require(p.edge.start(p.panel));
    bool passed = true;
    auto sample = [&](const char* name, bool occluded, bool fullCover, bool fullScreen,
                      bool listening) {
        p.pump(GetTickCount64() + 180);
        const auto& e = p.edge;
        const bool ok = e.covered() == occluded && e.fullyCovered() == fullCover &&
            e.fullscreen() == fullScreen && e.listening() == listening && !e.raised();
        log << name << '=' << ok << " covered=" << e.covered()
            << " full_cover=" << e.fullyCovered() << " fullscreen=" << e.fullscreen()
            << " listening=" << e.listening() << " raised=" << e.raised() << '\n';
        passed &= ok;
    };
    sample("clear", false, false, false, false);
    const int x = p.center.x, y = p.center.y;
    p.place(p.block, x + 64, y - 90, 200, 180);
    sample("partial", true, false, false, true);
    p.edge.setBusy(true);
    sample("busy", true, false, false, false);
    p.edge.setBusy(false);
    sample("resumed", true, false, false, true);
    p.place(p.block, x - 220, y - 120, 440, 240);
    sample("complete", true, true, false, true);
    p.place(p.block, x - 100, y - 200, 200, 100);
    sample("uncovered", false, false, false, false);
    const auto r = p.screen;
    p.place(p.block, r.left, r.top, r.right - r.left, r.bottom - r.top);
    sample("fullscreen_enter", false, false, true, false);
    ShowWindow(p.panel, SW_HIDE);
    sample("fullscreen_hidden", false, false, true, false);
    ShowWindow(p.block, SW_HIDE);
    sample("fullscreen_exit", false, false, false, false);
    p.showPanel();
    sample("restored", false, false, false, false);
    p.edge.stop();
    return passed;
}

// Classify just the centre of our own solid test patch on the GPU. The
// only CPU-visible resource is a 1x1 integer containing a class ID, never
// a colour or a capture texture. A blue normal identifies self-capture.
class Classifier {
    ComPtr<ID3D11ComputeShader> shader;
    ComPtr<ID3D11Texture2D> id, staging;
    ComPtr<ID3D11UnorderedAccessView> output;
public:
    explicit Classifier(ID3D11Device* device) {
        static constexpr char program[] = R"(
            Texture2D<float4> inputImage : register(t0);
            RWTexture2D<uint> result : register(u0);
            [numthreads(1,1,1)]
            void main() {
                uint w,h;
                inputImage.GetDimensions(w,h);
                float3 c=inputImage.Load(int3(w/2,h/2,0)).rgb;
                uint code=0;
                if (c.r>.5 && c.r>max(c.g,c.b)+.23) code=1;
                if (c.g>.5 && c.g>max(c.r,c.b)+.18) code=2;
                if (c.b>.8 && c.b>max(c.r,c.g)+.20) code=3;
                result[uint2(0,0)]=code;
            })";
        ComPtr<ID3DBlob> blob;
        check(D3DCompile(program, sizeof(program)-1, nullptr, nullptr, nullptr, "main", "cs_5_0",
                         D3DCOMPILE_ENABLE_STRICTNESS, 0, &blob, nullptr));
        check(device->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(),
                                           nullptr, &shader));
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = desc.Height = desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.Format = DXGI_FORMAT_R32_UINT;
        desc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
        check(device->CreateTexture2D(&desc, nullptr, &id));
        check(device->CreateUnorderedAccessView(id.Get(), nullptr, &output));
        desc.BindFlags = 0;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        check(device->CreateTexture2D(&desc, nullptr, &staging));
    }
    UINT read(ID3D11DeviceContext* context, ID3D11ShaderResourceView* source) {
        context->CSSetShader(shader.Get(), nullptr, 0);
        context->CSSetShaderResources(0, 1, &source);
        context->CSSetUnorderedAccessViews(0, 1, output.GetAddressOf(), nullptr);
        context->Dispatch(1, 1, 1);
        ID3D11UnorderedAccessView* empty = nullptr;
        context->CSSetUnorderedAccessViews(0, 1, &empty, nullptr);
        source = nullptr;
        context->CSSetShaderResources(0, 1, &source);
        context->CopyResource(staging.Get(), id.Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        check(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map));
        const UINT code = *static_cast<const UINT*>(map.pData);
        context->Unmap(staging.Get(), 0);
        return code;
    }
};

bool ownsPatch(const Probe& p) {
    RECT area{}, backing{};
    if (!GetWindowRect(p.panel, &area) || !GetWindowRect(p.block, &backing) ||
        !edge::contains(backing, area) || !PtInRect(&area, p.center) ||
        WindowFromPoint(p.center) != p.panel) return false;
    // Abort if another visible surface lies between the panel and our block.
    HWND w = p.panel;
    for (int i = 0; i < 128 && (w = GetWindow(w, GW_HWNDNEXT)) != nullptr; ++i) {
        if (w == p.block) return IsWindowVisible(w) != FALSE;
        RECT frame{};
        if (IsWindowVisible(w) && !IsIconic(w) && GetWindowRect(w, &frame) &&
            edge::overlaps(area, frame)) return false;
    }
    return false;
}

bool testWgc(Probe& p, std::ofstream& log) {
    Renderer renderer(p.panel);
    renderer.resize(kWidth, kHeight);
    Classifier classifier(renderer.device());
    Backdrop capture;
    p.background = kRed;
    p.place(p.block, p.center.x - 256, p.center.y - 144, 512, 288);
    p.showPanel();
    Frame f{};
    f.width = kWidth; f.height = kHeight; f.cx = kWidth / 2; f.cy = kHeight / 2;
    f.w = 240; f.h = 76; f.radius = 22;
    f.strength = 1; f.ior = 1.5f; f.thickness = .4f; f.sag = .125f; f.roughness = .026f;
    f.lightX = -.6f; f.lightY = -.8f; f.reflection = 1; f.adaptive = 1; f.view = 1;
    f.tw = float(p.screen.right - p.screen.left); f.th = float(p.screen.bottom - p.screen.top);
    f.sx = 1 / f.tw; f.sy = 1 / f.th;
    f.u = float(p.center.x - kWidth / 2 - p.screen.left) * f.sx;
    f.v = float(p.center.y - kHeight / 2 - p.screen.top) * f.sy;
    auto draw = [&] {
        renderer.draw(f, {f.w, f.h, f.radius}, capture.view());
        renderer.present();
    };
    draw();
    DwmFlush();
    require(ownsPatch(p));
    const bool started = capture.start(renderer.device(), p.panel, p.monitor, kFrame);
    log << "started=" << started << '\n';
    if (!started) return false;
    int samples = 0, matched[2]{}, marker = 0, unknown = 0;
    for (int epoch = 0; epoch < 8; ++epoch) {
        require(ownsPatch(p));
        f.view = epoch < 4 ? 1.0f : 0.0f;
        p.background = epoch % 2 ? kGreen : kRed;
        InvalidateRect(p.block, nullptr, FALSE);
        UpdateWindow(p.block);
        const auto until = GetTickCount64() + 280;
        bool seen = false;
        while (GetTickCount64() < until) {
            p.pump(until);
            if (!p.frame) continue;
            p.frame = false;
            require(ownsPatch(p));
            const bool changed = capture.poll(renderer.device(), renderer.context());
            require(capture.live());
            if (!changed || !capture.view()) continue;
            const auto code = classifier.read(renderer.context(), capture.view());
            ++samples;
            if (code == 3) ++marker;
            if (!code) ++unknown;
            if (code == (epoch % 2 ? 2u : 1u)) seen = true;
            draw();
        }
        if (seen) ++matched[epoch / 4];
    }
    capture.stop();
    DWORD affinity{};
    const bool readable = GetWindowDisplayAffinity(p.panel, &affinity) != FALSE;
    const bool stopped = !capture.live() && !capture.view();
    log << "samples=" << samples << "\nnormal_epochs_matched=" << matched[0]
        << "\nglass_epochs_matched=" << matched[1] << "\nself_marker_samples=" << marker
        << "\nunclassified_samples=" << unknown << "\nreleased=" << stopped
        << "\naffinity_restored=" << (readable ? int(affinity == WDA_NONE) : -1) << '\n';
    return matched[0] == 4 && matched[1] == 4 && !marker && stopped &&
           (!readable || affinity == WDA_NONE);
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR args, int) {
    const bool wgc = std::wcscmp(args, L"--wgc") == 0;
    if (!wgc && std::wcscmp(args, L"--edge") != 0) return 2;
    std::ofstream log(wgc ? "desktop-wgc.txt" : "desktop-edge.txt");
    if (!log) return 3;
    const auto start = GetTickCount64();
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const HRESULT hr = RoInitialize(RO_INIT_SINGLETHREADED);
    bool ok = false;
    try {
        luma::check(hr);
        Probe p;
        p.create(instance, wgc);
        ok = wgc ? testWgc(p, log) : testEdge(p, log);
        p.focusPreserved &= GetForegroundWindow() == p.foreground;
        log << "foreground_unchanged=" << p.focusPreserved << '\n';
        ok &= p.focusPreserved;
    } catch (...) {
        log << "aborted=1\n";
        ok = false;
    }
    if (SUCCEEDED(hr)) RoUninitialize();
    log << "elapsed_ms=" << GetTickCount64() - start << "\nok=" << ok << '\n';
    return ok && log ? 0 : 1;
}

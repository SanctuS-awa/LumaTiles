// Headless wallpaper probe. Never prints file paths or reads back image pixels.
#include "Backdrop.h"
#include <roapi.h>
#include <shobjidl.h>
#include <cstdio>
#include <clocale>

namespace {
using Microsoft::WRL::ComPtr;

void inspect(const wchar_t* label, const wchar_t* path) {
    bool empty = !path || !*path;
    DWORD error{};
    if (!empty && GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) error = GetLastError();
    std::wprintf(L"%ls.empty=%d %ls.attribute_error=%lu\n", label, empty, label, error);
}

int probe() {
    HMONITOR primary = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(primary, &info)) return 2;
    std::wprintf(L"screens=%d primary=%ldx%ld\n", GetSystemMetrics(SM_CMONITORS),
                 info.rcMonitor.right - info.rcMonitor.left, info.rcMonitor.bottom - info.rcMonitor.top);
    wchar_t current[32768]{};
    if (SystemParametersInfoW(SPI_GETDESKWALLPAPER, ARRAYSIZE(current), current, 0)) inspect(L"spi", current);
    else std::wprintf(L"spi.error=%lu\n", GetLastError());
    ComPtr<IDesktopWallpaper> shell;
    const auto created = CoCreateInstance(CLSID_DesktopWallpaper, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&shell));
    std::wprintf(L"shell.create=0x%08lX\n", created);
    if (shell) {
        UINT count{};
        shell->GetMonitorDevicePathCount(&count);
        DESKTOP_WALLPAPER_POSITION mode{};
        const auto modeResult = shell->GetPosition(&mode);
        std::wprintf(L"shell.count=%u position.hr=0x%08lX mode=%d\n", count, modeResult, int(mode));
        for (UINT i = 0; i < count; ++i) {
            LPWSTR id{};
            if (FAILED(shell->GetMonitorDevicePathAt(i, &id))) continue;
            RECT rect{};
            if (shell->GetMonitorRECT(id, &rect) == S_OK && EqualRect(&rect, &info.rcMonitor)) {
                LPWSTR path{};
                const auto hr = shell->GetWallpaper(id, &path);
                std::wprintf(L"primary.hr=0x%08lX spi_matches=%d\n", hr, path && _wcsicmp(current, path) == 0);
                inspect(L"primary", path);
                CoTaskMemFree(path);
            }
            CoTaskMemFree(id);
        }
    }
    ComPtr<ID3D11Device> device;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                 nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, nullptr))) return 3;
    luma::Backdrop bg;
    const bool loaded = bg.wallpaper(device.Get(), primary);
    const RECT bounds = bg.bounds();
    const bool ok = loaded && bg.view() && !bg.live() && EqualRect(&bounds, &info.rcMonitor);
    std::wprintf(L"wallpaper=%d status=%ls\n", ok, bg.status().c_str());
    bg.stop();
    return ok && !bg.view() ? 0 : 4;
}
} // namespace

int wmain() {
    std::setlocale(LC_ALL, ".UTF-8");
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(RoInitialize(RO_INIT_SINGLETHREADED))) return 1;
    int result = probe();
    RoUninitialize();
    return result;
}

#pragma once

#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <memory>
#include <string>
#include <array>
#include <cstdint>
#include <span>

namespace luma {

// A reusable, top-down BGRA image of the isolated Wallpaper Engine layer.
// One worker owns read(). Hand the completed frame to the UI without a copy,
// and wait for applyWallpaperFrame() to return before reusing the frame.
class WallpaperFrame final {
public:
    WallpaperFrame() = default;
    ~WallpaperFrame();
    WallpaperFrame(const WallpaperFrame&) = delete;
    WallpaperFrame& operator=(const WallpaperFrame&) = delete;
    bool read(HMONITOR monitor) noexcept;
    const std::uint32_t* pixels() const noexcept { return source_ ? bits_ : nullptr; }
    RECT bounds() const noexcept { return source_ ? bounds_ : RECT{}; }
    HWND source() const noexcept { return source_; }
private:
    friend class Backdrop;
    bool readLayer(HWND art, RECT screen) noexcept;
    bool prepare(RECT screen) noexcept;
    void release() noexcept;
    HDC dc_{};
    HBITMAP bitmap_{};
    HGDIOBJ prior_{};
    std::uint32_t* bits_{};
    RECT bounds_{};
    HWND source_{};
};

// All methods belong to the HWND thread. The SRV is borrowed until stop()
// or a change of source. bounds() is in physical virtual-desktop pixels.
class Backdrop final {
public:
    Backdrop();
    ~Backdrop();
    Backdrop(const Backdrop&) = delete;
    Backdrop& operator=(const Backdrop&) = delete;

    bool wallpaper(ID3D11Device*, HMONITOR, bool wallpaperLayer=false);
    // Changes are absolute physical desktop rectangles. The first frame from
    // each source initializes the entire texture, even if changes is empty.
    bool applyWallpaperFrame(ID3D11Device*, const WallpaperFrame&, std::span<const RECT> changes);
    // True only when the last wallpaper operation submitted pixel data.
    bool lastUpload() const noexcept { return uploaded_; }
    bool fromLayer(HWND source) const noexcept {return frameSource_==source && source;}
    // A separately hosted wallpaper surface, never the screen or icon view.
    static HWND wallpaperWindow(HMONITOR monitor);
    bool start(ID3D11Device*, HWND, HMONITOR, UINT frameMessage);
    // Called on frameMessage. True requests a redraw, including source loss.
    bool poll(ID3D11Device*, ID3D11DeviceContext*);
    void stop() noexcept;

    // Finalizes a dirty mip chain once, on demand, including after a move.
    ID3D11ShaderResourceView* view() const noexcept;
    RECT bounds() const noexcept { return bounds_; }
    bool lightBehind(RECT card,bool previous) const noexcept;
    std::wstring status() const { return status_; }
    bool live() const noexcept { return capture_ != nullptr; }

private:
    struct Capture;
    std::unique_ptr<Capture> capture_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> image_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view_;
    RECT bounds_{};
    bool uploaded_{};
    HWND frameSource_{};
    std::array<std::uint64_t,2> fingerprint_{};
    // Coarse, local wallpaper luminance for foreground text only.
    static constexpr int columns=160, rows=100;
    std::array<unsigned char,columns*rows> luma_{};
    std::wstring status_;
    void allocate(ID3D11Device*);
    void prepareWallpaper(ID3D11Device*, RECT screen);
    void updateLight(const std::uint32_t* pixels, RECT local);
};

} // namespace luma

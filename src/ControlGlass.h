#pragma once
#include <windows.h>
#include <cstdint>
#include <memory>
#include <vector>

namespace luma { class Renderer; struct Settings; }

namespace dock {
// Owned by the settings window on the shared renderer's UI thread.
// Recreate along with the graphics device. No HWND or desktop texture is read.
class ControlGlass final {
public:
    explicit ControlGlass(luma::Renderer* shared) noexcept;
    ~ControlGlass();
    ControlGlass(const ControlGlass&) = delete;
    ControlGlass& operator=(const ControlGlass&) = delete;

    // Top-down opaque 0xFFRRGGBB. Coordinates and radius are in image pixels,
    // contact offsets relative to the lens centre. Paint labels after success.
    // On failure draw the ordinary control instead.
    bool render(const std::vector<std::uint32_t>& bgra, int w, int h, RECT lens,
                float radius, const luma::Settings& style, float press,
                float offsetX, float offsetY, std::vector<std::uint32_t>& out) noexcept;
private:
    std::unique_ptr<luma::Renderer> canvas;
};
} // namespace dock

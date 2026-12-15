#include "ControlGlass.h"
#include "Presentation.h"
#include <algorithm>
#include <cmath>

namespace dock {
ControlGlass::ControlGlass(luma::Renderer* shared) noexcept {
    if (!shared || !shared->device() || FAILED(shared->device()->GetDeviceRemovedReason())) return;
    try {
        canvas = std::make_unique<luma::Renderer>(nullptr, false, shared);
    } catch (...) {
        // Graphics availability never determines whether settings can open.
    }
}
ControlGlass::~ControlGlass() = default;

bool ControlGlass::render(const std::vector<std::uint32_t>& bgra, int w, int h, RECT lens,
                          float radius, const luma::Settings& style, float press,
                          float offsetX, float offsetY, std::vector<std::uint32_t>& out) noexcept {
    constexpr int limit = D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    if (!canvas || w <= 0 || h <= 0 || w > limit || h > limit ||
        bgra.size() != size_t(w) * h || IsRectEmpty(&lens) ||
        !std::isfinite(radius) || !std::isfinite(press) ||
        !std::isfinite(offsetX) || !std::isfinite(offsetY)) return false;
    const RECT source{0, 0, w, h};
    RECT visible{};
    if (!IntersectRect(&visible, &source, &lens)) return false;
    const float width = float(double(lens.right) - lens.left);
    const float height = float(double(lens.bottom) - lens.top);
    const auto span = std::min(width, height);
    if (std::max(width, height) > 32.f * span) return false;
    const luma::Shape shape{width, height, std::clamp(radius, 0.f, span * .5f)};
    luma::Pose pose;
    pose.x = lens.left + width * .5f;
    pose.y = lens.top + height * .5f;
    pose.dx = offsetX;
    pose.dy = offsetY;
    pose.motion.force.x = std::clamp(press, 0.f, 1.f);
    pose.motion.light.x = pose.motion.force.x;
    const auto frame = pose.snapshot(style, w, h, source, false, false, shape);
    try {
        luma::check(canvas->device()->GetDeviceRemovedReason());
        canvas->resize(w, h);
        canvas->localScene(frame, shape, bgra, out);
        return true;
    } catch (...) {
        canvas.reset();
        return false;
    }
}
} // namespace dock

// Pure geometry test. All monitor and client rectangles are fixtures.
#include "Presentation.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <iterator>

namespace {
using namespace luma;
constexpr double tolerance = .001; // physical pixels
struct Display {
    LONG x, y, width, height, bottomInset;
    int dpi;
};
struct Metrics {
    unsigned frames{}, samples{};
    double maximum{};
};

bool verify(Metrics& metrics, Display d, int shapeIndex) {
    Settings settings;
    settings.scene = 6;
    settings.shape = shapeIndex;
    const Shape shape = shapes[shapeIndex];
    const float scale = float(d.dpi) / 96.f;
    const auto px = [scale](float dip) { return std::lround(dip * scale); };
    const LONG w = px(shape.width + 48), h = px(shape.height + 48);
    const LONG workBottom = d.y + d.height - d.bottomInset;
    // Match the host's client placement, including the 24 DIP shadow margin.
    const POINT home{d.x + (d.width - w) / 2, workBottom - px(12) - px(shape.height + 24)};
    const POINT drag{home.x + 79, home.y - 43};
    const POINT oppositeCorner{d.x + d.width - w, d.y};
    const POINT steps[]{
        home, drag, oppositeCorner, drag, home, // drag, reverse and return to the same desktop point
        {d.x, d.y}, {d.x + d.width - w, d.y + d.height - h},
        {d.x - w / 2, d.y + d.height / 2}, // partial overlap on either side
        {d.x + d.width - w / 2, d.y + d.height / 2}
    };
    const POINT anchor{home.x + w / 2, home.y + h / 2};
    for (unsigned step = 0; step < std::size(steps); ++step) {
        const auto origin = steps[step];
        const RECT source{d.x - origin.x, d.y - origin.y,
                          d.x + d.width - origin.x, d.y + d.height - origin.y};
        Pose pose;
        pose.scale = scale;
        pose.motion.force.x = (step == 1 || step == 2) ? 1.f : 0.f;
        pose.motion.lift.x = step == 3 ? .5f : 0.f;
        pose.x = float(w) * .5f;
        pose.y = float(h) * .5f - 12.f * scale * pose.motion.lift.x;
        pose.dx = .21f * shape.width * scale;
        pose.dy = -.14f * shape.height * scale;
        const Frame f = pose.snapshot(settings, unsigned(w), unsigned(h), source, true, false);
        ++metrics.frames;
        if (f.tw != float(d.width) || f.th != float(d.height) || f.scene != 0 || f.fallback != 0) return false;
        if (step == 0) {
            const double gap = double(workBottom - origin.y) - f.cy - .5 * f.h;
            if (std::abs(gap - 12.0 * scale) > 1.0) return false;
            if (d.width == 2560 && d.height == 1600 && d.dpi == 144 && shapeIndex == 0 &&
                (double(origin.x - d.x) + f.cx != 1280 || double(origin.y - d.y) + f.cy != 1531-d.bottomInset ||
                 f.w != 696 || f.h != 102 || gap != 18)) return false;
        }
        auto sample = [&](float x, float y) {
            // The oracle translates in integer physical space. The shader
            // takes the independent float UV path in Glass.hlsl screenUV().
            const double expectedX = (origin.x - d.x) + double(x);
            const double expectedY = (origin.y - d.y) + double(y);
            if (expectedX < 0 || expectedX >= d.width || expectedY < 0 || expectedY >= d.height)
                return true; // only this monitor's texels have a defined mapping
            const float actualX = (f.u + x * f.sx) * f.tw;
            const float actualY = (f.v + y * f.sy) * f.th;
            if (!std::isfinite(actualX) || !std::isfinite(actualY)) return false;
            const double error = std::max(std::abs(actualX - expectedX), std::abs(actualY - expectedY));
            ++metrics.samples;
            metrics.maximum = std::max(metrics.maximum, error);
            return error <= tolerance;
        };
        // Pixel centres, glass centre, contact and both sides of the aperture.
        for (float x : {.5f, f.cx - f.w * .49f, f.cx, f.cx + f.w * .49f, f.width - .5f})
            for (float y : {.5f, f.cy - f.h * .49f, f.cy, f.cy + f.h * .49f, f.height - .5f})
                if (!sample(x, y)) return false;
        if (!sample(f.tx, f.ty)) return false;
        // Holding the same background texel while the glass moves must not
        // let pressure, lift, or direction of travel shift the UV origin.
        if (step < 5 && step != 2 &&
            !sample(float(anchor.x - origin.x) + .5f, float(anchor.y - origin.y) + .5f)) return false;
    }
    return true;
}
} // namespace

int main() {
    constexpr Display screens[]{
        {0, 0, 2560, 1600, 0, 144},
        {0, 0, 2560, 1600, 72, 144}, {-2560, -320, 2560, 1600, 72, 144},
        {-1920, 0, 1920, 1080, 48, 96}, {2560, 127, 1920, 1200, 60, 120},
        {320, -1800, 2880, 1800, 84, 168}, {0, 1600, 3840, 2160, 96, 192},
        {-3840, -2160, 3840, 2160, 0, 240}
    };
    Metrics metrics;
    for (auto screen : screens) {
        for (int i = 0; i < int(std::size(luma::shapes)); ++i) {
            if (!verify(metrics, screen, i)) {
                std::cerr << "mapping failed at " << screen.x << ',' << screen.y
                          << " dpi=" << screen.dpi << " shape=" << i
                          << " frame=" << metrics.frames << " max_error_px=" << metrics.maximum << '\n';
                return 1;
            }
        }
    }
    std::cout << "frames=" << metrics.frames << " samples=" << metrics.samples
              << " max_error_px=" << metrics.maximum << " tolerance_px=" << tolerance << '\n';
    return 0;
}

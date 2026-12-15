#pragma once
#include <vector>
#include <cstdint>
namespace luma {
struct Shape { float width, height, radius; bool continuous=false; };
// Local coordinates from the top left of the visible aperture, before zoom.
bool inside(Shape shape, float x, float y) noexcept;
inline constexpr Shape shapes[]={{464,68,20},{240,76,22},{680,64,18},{160,128,38}};
struct Vertex { float x,y,u,gx,gy; };
struct Surface {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    int columns{}, rows{}, iterations{};
    double residual{};
    explicit Surface(Shape shape, int resolution=84);
};
}

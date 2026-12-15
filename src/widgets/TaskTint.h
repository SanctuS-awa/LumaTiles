#pragma once
#include <cstdint>
#include <iterator>

namespace widgets {
// Stored indices are stable. 0 always inherits the actual foreground, including
// the OS high-contrast text color. Color values are sRGB in 0xRRGGBB order.
struct TaskColor {
    const wchar_t* name;
    uint32_t onLight, onDark;
};
inline constexpr TaskColor taskColors[] = {
    {L"跟随文字", 0x0e1420, 0xffffff},
    {L"绿色", 0x087c3e, 0x54ed89},
    {L"蓝色", 0x005ec4, 0x76ccff},
    {L"橙色", 0xac4e00, 0xffb759},
    {L"粉色", 0xbf225b, 0xff84ae},
    {L"紫色", 0x7735c1, 0xce9dff},
};
inline constexpr int taskTintCount = int(std::size(taskColors));
inline constexpr uint32_t taskTintRgb(int index,bool light){
    const auto& color=taskColors[index>=0&&index<taskTintCount?index:0];
    return light?color.onLight:color.onDark;
}
} // namespace widgets

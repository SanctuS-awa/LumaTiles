#pragma once
#include <windows.h>
#include <memory>
#include <vector>

namespace luma { class Renderer; }

namespace dock {
struct Tile {
    float x=0, y=0, pixels=0;
    bool focused=false;
};
struct Overlay {
    std::vector<Tile> icons;
    Tile empty{};
    Tile gear{};
    float gearLight=0;
    bool showEmpty=false;
    int front=-1;
    float insertX=-1;
    float scale=1;
    bool highContrast=false;
};

class DockVisual {
public:
    DockVisual();
    ~DockVisual();
    // Copies Shell artwork immediately. HICON ownership stays with the caller.
    void setIcons(const std::vector<HICON>& icons);
    void draw(luma::Renderer& renderer,const Overlay& overlay);
private:
    struct State;
    std::unique_ptr<State> state;
};
}

#pragma once
#include "Layout.h"
#include <memory>

namespace widgets {
// Coordinates are physical screen pixels of the visible glass, without HWND padding.
struct GridItem {
    int index;
    RECT rect;
};
struct GridPlan {
    bool valid=false;
    RECT target{};
    std::vector<GridItem> moves;
    std::vector<RECT> cells;
};

// The moving card is not included in others. A rejected plan has no moves.
GridPlan planGrid(const Layout& moving,POINT proposedTopLeft,
                  const std::vector<GridItem>& others,RECT dock);

class GridOverlay {
public:
    GridOverlay();
    ~GridOverlay();
    GridOverlay(const GridOverlay&)=delete;
    GridOverlay& operator=(const GridOverlay&)=delete;
    void show(const GridPlan& plan,const Layout& moving);
    void hide();
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
} // namespace widgets

#pragma once
#include "Widgets.h"
#include <d2d1.h>

namespace widgets {
// All positions are local DIPs, including the child Edit and its DWrite
// counterpart. Keep the same number and height of rows in both sizes.
struct TaskLayout {
    static constexpr int rows=4;
    static constexpr float inputY=60;
    const float width,bullet,textLeft,textRight,addX,cancelX,font;

    explicit constexpr TaskLayout(bool large)
        :width(float(large?wide:side)),bullet(large?27.f:25.f),
         textLeft(large?45.f:39.f),textRight(width-(large?19.f:14.f)),
         addX(width-(large?29.f:25.f)),cancelX(addX-(large?43.f:35.f)),
         font(large?14.f:13.f){}

    float textWidth() const {return textRight-textLeft;}
    float inputWidth() const {return textWidth()-2;}
    D2D1_RECT_F add() const {return {(cancelX+addX)*.5f,5,width-7,42};}
    D2D1_RECT_F cancel() const {return {cancelX-(addX-cancelX)*.5f,5,add().left,42};}
    D2D1_RECT_F empty() const {return {10,42,width-10,156};}
    D2D1_RECT_F row(int n,int count) const {
        const float pitch=count<rows?36.f:28.f;
        const float top=42.f+pitch*n;
        return {10,top,width-10,top+pitch};
    }
};
} // namespace widgets

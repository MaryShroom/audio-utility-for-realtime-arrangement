#pragma once

#include "ui/Layout2D.hpp"

#include <algorithm>
#include <cstdint>

namespace aura::ui {

// Resizing a floating panel from any of its four edges or corners (shared by the bottom tabs and the
// side panels). The edges are a bit mask.
namespace floatresize {

constexpr std::uint8_t kLeft = 1;
constexpr std::uint8_t kRight = 2;
constexpr std::uint8_t kTop = 4;
constexpr std::uint8_t kBottom = 8;
constexpr float kTopEdge = 3.0f;   // the top edge is thin: the title bar right below it is for moving

// Which edges of `r` the point (x, y) is on (0: none). The caller checks that the point is inside `r`.
[[nodiscard]] inline std::uint8_t edgesAt(RectPx r, float edge, float x, float y) noexcept {
    std::uint8_t e = 0;
    if (x < r.x + edge) e |= kLeft;
    if (x >= r.x + r.w - edge) e |= kRight;
    if (y < r.y + kTopEdge) e |= kTop;
    if (y >= r.y + r.h - edge) e |= kBottom;
    return e;
}

// The rect after dragging `edges` of `start` by (dx, dy). Never smaller than the minimum and never
// past the window (vw x vh): the edge being dragged stops there.
[[nodiscard]] inline RectPx apply(RectPx start, std::uint8_t edges, float dx, float dy,
                                  float minW, float minH, float vw, float vh) noexcept {
    RectPx n = start;
    if (edges & kRight) {
        n.w = std::clamp(start.w + dx, minW, std::max(minW, vw - start.x));
    }
    if (edges & kLeft) {
        const float right = start.x + start.w;
        const float x = std::clamp(start.x + dx, 0.0f, std::max(0.0f, right - minW));
        n.x = x;
        n.w = right - x;
    }
    if (edges & kBottom) {
        n.h = std::clamp(start.h + dy, minH, std::max(minH, vh - start.y));
    }
    if (edges & kTop) {
        const float bottom = start.y + start.h;
        const float y = std::clamp(start.y + dy, 0.0f, std::max(0.0f, bottom - minH));
        n.y = y;
        n.h = bottom - y;
    }
    return n;
}

} // namespace floatresize
} // namespace aura::ui

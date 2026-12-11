#pragma once

#include "ui/QuadBatch.hpp"

#include <algorithm>
#include <cmath>

namespace aura::ui {

struct RectPx {
    float x{0.0f};
    float y{0.0f}; // Top edge in pixels (0 = top of viewport)
    float w{0.0f};
    float h{0.0f};
};

struct RectNdc {
    float left{-1.0f};
    float bottom{-1.0f};
    float right{-1.0f};
    float top{-1.0f};
};

[[nodiscard]] inline RectPx sanitizeRectPx(RectPx r, int viewportW, int viewportH) noexcept {
    if (viewportW <= 0 || viewportH <= 0) {
        return RectPx{};
    }
    if (!std::isfinite(r.x)) r.x = 0.0f;
    if (!std::isfinite(r.y)) r.y = 0.0f;
    if (!std::isfinite(r.w)) r.w = 0.0f;
    if (!std::isfinite(r.h)) r.h = 0.0f;

    const float maxW = static_cast<float>(viewportW);
    const float maxH = static_cast<float>(viewportH);

    r.x = std::clamp(r.x, 0.0f, maxW);
    r.y = std::clamp(r.y, 0.0f, maxH);
    r.w = std::clamp(r.w, 0.0f, std::max(0.0f, maxW - r.x));
    r.h = std::clamp(r.h, 0.0f, std::max(0.0f, maxH - r.y));
    return r;
}

[[nodiscard]] inline RectNdc toNdc(RectPx px, int viewportW, int viewportH) noexcept {
    if (viewportW <= 0 || viewportH <= 0 || px.w <= 0.0f || px.h <= 0.0f) {
        return RectNdc{};
    }

    const float invW = 2.0f / static_cast<float>(viewportW);
    const float invH = 2.0f / static_cast<float>(viewportH);

    const float left = (px.x * invW) - 1.0f;
    const float right = ((px.x + px.w) * invW) - 1.0f;

    // Top-down pixel Y maps to +1.0 (top) down to -1.0 (bottom) in NDC
    const float top = 1.0f - (px.y * invH);
    const float bottom = 1.0f - ((px.y + px.h) * invH);

    return RectNdc{
        .left = left,
        .bottom = bottom,
        .right = right,
        .top = top,
    };
}

inline void addRectPx(
    QuadBatch& batch,
    RectPx rawPx,
    int viewportW,
    int viewportH,
    float r,
    float g,
    float b
) noexcept {
    const RectPx clamped = sanitizeRectPx(rawPx, viewportW, viewportH);
    if (clamped.w <= 0.0f || clamped.h <= 0.0f) return;

    const RectNdc ndc = toNdc(clamped, viewportW, viewportH);
    batch.addQuad(ndc.left, ndc.bottom, ndc.right, ndc.top, r, g, b);
}

} // namespace aura::ui

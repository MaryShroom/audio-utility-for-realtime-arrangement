#pragma once

// 2D drawing and input basics. Pixel coordinates start at the top left; QuadBatch takes NDC (-1..1).

#include "ui/QuadBatch.hpp"

#include <SDL2/SDL_opengl.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <array>
#include <utility>
#include <cstdint>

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

struct MainLayout {
    // Top
    RectPx transport{};

    // Left
    RectPx leftPanel{};
    RectPx leftResizeHandle{};
    bool leftPanelVisible{true};
    bool leftCollapsed{false};
    float leftPanelMinW{0.0f};
    float leftPanelMaxW{0.0f};

    // Center
    RectPx timeline{};

    // Right
    RectPx rightPanel{};
    RectPx rightResizeHandle{};
    bool rightPanelVisible{true};
    bool rightCollapsed{false};
    float rightPanelMinW{0.0f};
    float rightPanelMaxW{0.0f};

    // Bottom
    RectPx mixer{};
    bool mixerVisible{true};
    RectPx resizeHandle{};
    bool collapsed{false};
    float panelMinH{0.0f};   // limits for the user-resized bottom panel (0 = not resizable now)
    float panelMaxH{0.0f};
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

[[nodiscard]] inline RectPx snapRectPx(RectPx r, int viewportW, int viewportH) noexcept {
    RectPx c = sanitizeRectPx(r, viewportW, viewportH);
    if (c.w <= 0.0f || c.h <= 0.0f) {
        return RectPx{};
    }

    const float maxW = static_cast<float>(viewportW);
    const float maxH = static_cast<float>(viewportH);

    const float x0 = std::clamp(std::floor(c.x), 0.0f, maxW);
    const float y0 = std::clamp(std::floor(c.y), 0.0f, maxH);
    const float x1 = std::clamp(std::round(c.x + c.w), x0, maxW);
    const float y1 = std::clamp(std::round(c.y + c.h), y0, maxH);

    return RectPx{
        .x = x0,
        .y = y0,
        .w = std::max(0.0f, x1 - x0),
        .h = std::max(0.0f, y1 - y0),
    };
}

// Emits a crisp 4-quad border outline around a pixel-space rectangle using QuadBatch.
// Top and bottom bars span full width; left and right bars sit between them
// so corner pixels are not overdrawn.
inline void emitRectOutlinePx(
    QuadBatch& batch,
    const RectPx& rect,
    int viewportW,
    int viewportH,
    float thickness,
    float r,
    float g,
    float b
) noexcept {
    if (thickness <= 0.0f || viewportW <= 0 || viewportH <= 0) return;

    const RectPx box = snapRectPx(rect, viewportW, viewportH);
    if (box.w < 1.0f || box.h < 1.0f) return;

    const float desiredT = std::max(1.0f, std::round(thickness));
    const float t = std::min({desiredT, box.w * 0.5f, box.h * 0.5f});
    if (t <= 0.0f) return;

    auto pushPxRect = [&](float x, float y, float w, float h) noexcept {
        const RectPx snapped = snapRectPx(RectPx{x, y, w, h}, viewportW, viewportH);
        if (snapped.w <= 0.0f || snapped.h <= 0.0f) return;
        const RectNdc ndc = toNdc(snapped, viewportW, viewportH);
        batch.addQuad(ndc.left, ndc.bottom, ndc.right, ndc.top, r, g, b);
    };

    // Top edge
    pushPxRect(box.x, box.y, box.w, t);
    // Bottom edge
    pushPxRect(box.x, box.y + box.h - t, box.w, t);
    // Left edge (between top and bottom)
    const float innerH = std::max(0.0f, box.h - 2.0f * t);
    pushPxRect(box.x, box.y + t, t, innerH);
    // Right edge (between top and bottom)
    pushPxRect(box.x + box.w - t, box.y + t, t, innerH);
}

[[nodiscard]] inline bool pointInRect(RectPx r, float px, float py) noexcept {
    if (r.w <= 0.0f || r.h <= 0.0f) return false;
    return px >= r.x && px <= (r.x + r.w) && py >= r.y && py <= (r.y + r.h);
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

// Computes the main window's panel rectangles, folding panels that do not fit.
[[nodiscard]] inline MainLayout computeMainLayout(
    int viewportW,
    int viewportH,
    bool allowMixer = true,
    float preferredPanelH = 0.0f,
    bool panelCollapsed = false,
    bool allowSidePanels = true,
    float preferredLeftW = 0.0f,
    bool leftCollapsed = false,
    float preferredRightW = 0.0f,
    bool rightCollapsed = false,
    bool leftFloating = false,    // a floating side panel is not in the layout: the timeline takes its place
    bool rightFloating = false
) noexcept {
    MainLayout out{};
    if (viewportW <= 0 || viewportH <= 0) return out;

    const float w = static_cast<float>(viewportW);
    const float h = static_cast<float>(viewportH);

    constexpr float kPad = 8.0f;
    constexpr float kGap = 6.0f;
    constexpr float kCollapsedH = 18.0f;
    constexpr float kTransportH = 48.0f;
    constexpr float kMinTimelineH = 88.0f;
    constexpr float kPreferredPanelDefaultH = 242.0f;
    constexpr float kMinExpandedPanelH = 156.0f;
    constexpr float kPanelShare = 0.34f;
    constexpr float kSideCollapsedW = 28.0f;
    constexpr float kMinExpandedSideW = 160.0f;
    constexpr float kPreferredSideDefaultW = 170.0f;
    constexpr float kSideShare = 0.18f;
    constexpr float kMinTimelineW = 400.0f;

    const float innerW = std::max(0.0f, w - 2.0f * kPad);
    const float maxContentH = std::max(0.0f, h - 2.0f * kPad);
    const float transportH = std::min(kTransportH, maxContentH);

    out.transport = snapRectPx(RectPx{kPad, kPad, innerW, transportH}, viewportW, viewportH);

    const float belowTransportY = kPad + transportH + kGap;
    const float remainingH = std::max(0.0f, (h - kPad) - belowTransportY);

    // A bottom panel that does not fit folds into its tab strip instead of vanishing, so there
    // is always a button to bring it back. `collapsed` reports what is actually shown.
    const bool panelFits = remainingH >= (kMinTimelineH + kGap + kMinExpandedPanelH);
    const bool panelFolded = panelCollapsed || !panelFits;
    out.collapsed = panelFolded;
    float middleY = belowTransportY;
    float middleH = remainingH;

    if (allowMixer && panelFolded && remainingH >= (kMinTimelineH + kGap + kCollapsedH)) {
        const float panelH = kCollapsedH;
        middleH = std::max(0.0f, remainingH - panelH - kGap);
        out.mixer = snapRectPx(RectPx{kPad, belowTransportY + middleH + kGap, innerW, panelH}, viewportW, viewportH);
        out.mixerVisible = true;
    } else if (allowMixer && !panelFolded) {
        const float maxAllowedPanelH = std::max(kMinExpandedPanelH, remainingH - kMinTimelineH - kGap);
        const float desiredH = (preferredPanelH > 0.0f)
            ? preferredPanelH
            : std::min(kPreferredPanelDefaultH, std::max(kMinExpandedPanelH, remainingH * kPanelShare));
        const float panelH = std::clamp(desiredH, kMinExpandedPanelH, maxAllowedPanelH);
        middleH = std::max(0.0f, remainingH - panelH - kGap);

        const float handleY = belowTransportY + middleH;
        out.resizeHandle = snapRectPx(RectPx{kPad, handleY, innerW, kGap}, viewportW, viewportH);
        const float panelY = handleY + kGap;
        out.mixer = snapRectPx(RectPx{kPad, panelY, innerW, panelH}, viewportW, viewportH);
        out.panelMinH = kMinExpandedPanelH;
        out.panelMaxH = maxAllowedPanelH;
        out.mixerVisible = true;
    } else {
        out.mixerVisible = false;
    }

    // Not enough width: the right panel (inspector) folds into its strip first, then the left
    // one (browser). Widening the window brings them back; the user's own choice is untouched.
    bool leftFolded = leftCollapsed;
    bool rightFolded = rightCollapsed;
    auto widthNeeded = [&]() noexcept {
        return kMinTimelineW
            + (leftFloating ? 0.0f : (leftFolded ? kSideCollapsedW : kMinExpandedSideW + kGap))
            + (rightFloating ? 0.0f : (rightFolded ? kSideCollapsedW : kMinExpandedSideW + kGap));
    };
    if (!rightFloating && widthNeeded() > innerW) rightFolded = true;
    if (!leftFloating && widthNeeded() > innerW) leftFolded = true;
    out.leftCollapsed = leftFloating ? false : leftFolded;
    out.rightCollapsed = rightFloating ? false : rightFolded;

    float curX = kPad;
    float availW = innerW;

    float lw = 0.0f;
    float rightW = 0.0f;

    if (allowSidePanels && middleH > 0.0f) {
        const float reserveForRight = rightFloating ? 0.0f
            : (rightFolded ? kSideCollapsedW : (kMinExpandedSideW + kGap));
        if (leftFloating) {
            // no left panel
        } else if (!leftFolded && innerW >= (kMinTimelineW + kMinExpandedSideW + kGap + reserveForRight)) {
            const float maxLeft = std::max(kMinExpandedSideW, innerW - kMinTimelineW - kGap - reserveForRight);
            const float desiredL = (preferredLeftW > 0.0f)
                ? preferredLeftW
                : std::min(kPreferredSideDefaultW, std::max(kMinExpandedSideW, innerW * kSideShare));
            lw = std::clamp(desiredL, kMinExpandedSideW, maxLeft);
        } else if (leftFolded && innerW >= (kMinTimelineW + kSideCollapsedW)) {
            lw = std::min(kSideCollapsedW, innerW - kMinTimelineW);
        }

        const float usedLeftAndGap = (lw > 0.0f) ? (lw + (!leftFolded ? kGap : 0.0f)) : 0.0f;
        const float availForRightAndTimeline = std::max(0.0f, innerW - usedLeftAndGap);

        if (rightFloating) {
            // no right panel
        } else if (!rightFolded && availForRightAndTimeline >= (kMinTimelineW + kMinExpandedSideW + kGap)) {
            const float maxRight = std::max(kMinExpandedSideW, availForRightAndTimeline - kMinTimelineW - kGap);
            const float desiredR = (preferredRightW > 0.0f)
                ? preferredRightW
                : std::min(kPreferredSideDefaultW, std::max(kMinExpandedSideW, innerW * kSideShare));
            rightW = std::clamp(desiredR, kMinExpandedSideW, maxRight);
        } else if (rightFolded && availForRightAndTimeline >= (kMinTimelineW + kSideCollapsedW)) {
            rightW = std::min(kSideCollapsedW, availForRightAndTimeline - kMinTimelineW);
        }

        out.leftPanelMinW = kMinExpandedSideW;
        out.leftPanelMaxW = std::max(
            kMinExpandedSideW,
            innerW - kMinTimelineW - kGap - rightW - ((rightW > 0.0f && !rightFolded) ? kGap : 0.0f)
        );
        out.rightPanelMinW = kMinExpandedSideW;
        out.rightPanelMaxW = std::max(
            kMinExpandedSideW,
            innerW - kMinTimelineW - kGap - lw - ((lw > 0.0f && !leftFolded) ? kGap : 0.0f)
        );
    }

    if (lw > 0.0f) {
        out.leftPanel = snapRectPx(RectPx{curX, middleY, lw, middleH}, viewportW, viewportH);
        out.leftPanelVisible = true;
        curX += lw;
        availW = std::max(0.0f, availW - lw);
        if (!leftFolded && availW >= kGap) {
            out.leftResizeHandle = snapRectPx(RectPx{curX, middleY, kGap, middleH}, viewportW, viewportH);
            curX += kGap;
            availW = std::max(0.0f, availW - kGap);
        }
    }

    float rightEdgeLimit = kPad + innerW;
    if (rightW > 0.0f) {
        const float rightX = kPad + innerW - rightW;
        out.rightPanel = snapRectPx(RectPx{rightX, middleY, rightW, middleH}, viewportW, viewportH);
        out.rightPanelVisible = true;
        if (!rightFolded) {
            const float handleX = rightX - kGap;
            out.rightResizeHandle = snapRectPx(RectPx{handleX, middleY, kGap, middleH}, viewportW, viewportH);
            rightEdgeLimit = handleX;
        } else {
            rightEdgeLimit = rightX;
        }
    }

    const float timelineW = std::max(0.0f, rightEdgeLimit - curX);
    out.timeline = snapRectPx(RectPx{curX, middleY, timelineW, middleH}, viewportW, viewportH);

    return out;
}

// Adds a pixel-space rectangle while guaranteeing QuadBatch never exceeds kMaxQuads (256).
// Callers still call batch.begin() before a frame/pass and batch.flush() at the end of a pass.
inline bool addRectPxSafe(
    QuadBatch& batch,
    RectPx rawPx,
    int viewportW,
    int viewportH,
    float r,
    float g,
    float b,
    std::size_t reserveQuads = 1
) noexcept {
    const RectPx clamped = sanitizeRectPx(rawPx, viewportW, viewportH);
    if (clamped.w <= 0.0f || clamped.h <= 0.0f) return false;

    const std::size_t needed = std::max<std::size_t>(1, reserveQuads);
    if (batch.quadCount() + needed > QuadBatch::kMaxQuads) {
        batch.flush();
        batch.begin();
    }

    if (batch.quadCount() >= QuadBatch::kMaxQuads) return false;

    const RectNdc ndc = toNdc(clamped, viewportW, viewportH);
    batch.addQuad(ndc.left, ndc.bottom, ndc.right, ndc.top, r, g, b);
    return true;
}

inline void addCirclePx(
    QuadBatch& batch,
    float centerX,
    float centerY,
    float radiusPx,
    int viewportW,
    int viewportH,
    float r,
    float g,
    float b,
    int segments = 0
) noexcept {
    if (viewportW <= 0 || viewportH <= 0 || radiusPx <= 0.0f) return;

    const float snappedCx = std::round(centerX);
    const float snappedCy = std::round(centerY);
    const float ndcCx = (snappedCx * (2.0f / static_cast<float>(viewportW))) - 1.0f;
    const float ndcCy = 1.0f - (snappedCy * (2.0f / static_cast<float>(viewportH)));

    const float rx = radiusPx * (2.0f / static_cast<float>(viewportW));
    const float ry = radiusPx * (2.0f / static_cast<float>(viewportH));

    batch.addCircle(ndcCx, ndcCy, rx, ry, r, g, b, segments);
}

inline void emitClippedTrianglePx(
    QuadBatch& batch,
    float ax, float ay,
    float bx, float by,
    float cx, float cy,
    RectPx clip,
    int viewportW,
    int viewportH,
    float r, float g, float b,
    float covA = 1.0f,
    float covB = 1.0f,
    float covC = 1.0f
) noexcept {
    if (viewportW <= 0 || viewportH <= 0 || clip.w <= 0.0f || clip.h <= 0.0f) return;
    if (!std::isfinite(ax) || !std::isfinite(ay) ||
        !std::isfinite(bx) || !std::isfinite(by) ||
        !std::isfinite(cx) || !std::isfinite(cy)) {
        return;
    }

    auto cleanCov = [](float c) noexcept -> float {
        if (!std::isfinite(c)) return 1.0f;
        return std::clamp(c, 0.0f, 1.0f);
    };

    struct Pt {
        float x;
        float y;
        float cov;
    };

    constexpr std::size_t kMaxPoly = 8;
    std::array<Pt, kMaxPoly> poly{
        Pt{ax, ay, cleanCov(covA)},
        Pt{bx, by, cleanCov(covB)},
        Pt{cx, cy, cleanCov(covC)}
    };
    std::size_t count = 3;

    const float left = clip.x;
    const float right = clip.x + clip.w;
    const float top = clip.y;
    const float bottom = clip.y + clip.h;

    auto clipAgainstEdge = [&](auto isInside, auto intersect) noexcept {
        if (count == 0) return;
        std::array<Pt, kMaxPoly> next{};
        std::size_t nextCount = 0;

        auto pushPt = [&](Pt p) noexcept {
            if (nextCount < kMaxPoly) {
                next[nextCount++] = p;
            }
        };

        Pt prev = poly[count - 1];
        bool prevIn = isInside(prev);

        for (std::size_t i = 0; i < count; ++i) {
            const Pt cur = poly[i];
            const bool curIn = isInside(cur);
            if (curIn) {
                if (!prevIn) pushPt(intersect(prev, cur));
                pushPt(cur);
            } else if (prevIn) {
                pushPt(intersect(prev, cur));
            }
            prev = cur;
            prevIn = curIn;
        }

        poly = next;
        count = nextCount;
    };

    // Left edge: x >= left
    clipAgainstEdge(
        [&](Pt p) noexcept { return p.x >= left; },
        [&](Pt a, Pt b) noexcept {
            const float dx = b.x - a.x;
            const float t = (std::fabs(dx) > 1e-6f) ? std::clamp((left - a.x) / dx, 0.0f, 1.0f) : 0.0f;
            return Pt{left, a.y + t * (b.y - a.y), a.cov + t * (b.cov - a.cov)};
        }
    );

    // Right edge: x <= right
    clipAgainstEdge(
        [&](Pt p) noexcept { return p.x <= right; },
        [&](Pt a, Pt b) noexcept {
            const float dx = b.x - a.x;
            const float t = (std::fabs(dx) > 1e-6f) ? std::clamp((right - a.x) / dx, 0.0f, 1.0f) : 0.0f;
            return Pt{right, a.y + t * (b.y - a.y), a.cov + t * (b.cov - a.cov)};
        }
    );

    // Top edge: y >= top
    clipAgainstEdge(
        [&](Pt p) noexcept { return p.y >= top; },
        [&](Pt a, Pt b) noexcept {
            const float dy = b.y - a.y;
            const float t = (std::fabs(dy) > 1e-6f) ? std::clamp((top - a.y) / dy, 0.0f, 1.0f) : 0.0f;
            return Pt{a.x + t * (b.x - a.x), top, a.cov + t * (b.cov - a.cov)};
        }
    );

    // Bottom edge: y <= bottom
    clipAgainstEdge(
        [&](Pt p) noexcept { return p.y <= bottom; },
        [&](Pt a, Pt b) noexcept {
            const float dy = b.y - a.y;
            const float t = (std::fabs(dy) > 1e-6f) ? std::clamp((bottom - a.y) / dy, 0.0f, 1.0f) : 0.0f;
            return Pt{a.x + t * (b.x - a.x), bottom, a.cov + t * (b.cov - a.cov)};
        }
    );

    if (count < 3) return;

    const float invW = 2.0f / static_cast<float>(viewportW);
    const float invH = 2.0f / static_cast<float>(viewportH);
    auto toNdcX = [&](float px) noexcept { return (px * invW) - 1.0f; };
    auto toNdcY = [&](float py) noexcept { return 1.0f - (py * invH); };

    for (std::size_t i = 1; i + 1 < count; ++i) {
        const Pt& p0 = poly[0];
        const Pt& p1 = poly[i];
        const Pt& p2 = poly[i + 1];

        if (p0.cov < 0.999f || p1.cov < 0.999f || p2.cov < 0.999f) {
            batch.addTriangleCoverage(
                toNdcX(p0.x), toNdcY(p0.y), p0.cov,
                toNdcX(p1.x), toNdcY(p1.y), p1.cov,
                toNdcX(p2.x), toNdcY(p2.y), p2.cov,
                r, g, b
            );
        } else {
            batch.addTriangle(
                toNdcX(p0.x), toNdcY(p0.y),
                toNdcX(p1.x), toNdcY(p1.y),
                toNdcX(p2.x), toNdcY(p2.y),
                r, g, b
            );
        }
    }
}

inline void emitClippedCirclePx(
    QuadBatch& batch,
    float centerX,
    float centerY,
    float radiusPx,
    RectPx clip,
    int viewportW,
    int viewportH,
    float r, float g, float b,
    int segments = 64,
    float featherPx = 1.0f
) noexcept {
    if (viewportW <= 0 || viewportH <= 0 || radiusPx <= 0.0f || clip.w <= 0.0f || clip.h <= 0.0f)
        return;

    const float cx = std::round(centerX);
    const float cy = std::round(centerY);
    const float outerR = radiusPx + featherPx * 0.5f;
    if (cx - outerR > clip.x + clip.w || cx + outerR < clip.x ||
        cy - outerR > clip.y + clip.h || cy + outerR < clip.y) return;

    const float coreR = std::max(0.0f, radiusPx - featherPx * 0.5f);

    constexpr float kTwoPi = 6.28318530717958647692f;
    const int segs = std::clamp(segments, 8, 128);
    const float step = kTwoPi / static_cast<float>(segs);

    float prevCos = 1.0f, prevSin = 0.0f;

    for (int i = 1; i <= segs; ++i) {
        const float angle = (i == segs) ? 0.0f : (static_cast<float>(i) * step);
        const float c = std::cos(angle), sn = std::sin(angle);

        const float ax = cx + coreR * prevCos,  ay = cy + coreR * prevSin;   // core, previous
        const float bx = cx + coreR * c,        by = cy + coreR * sn;        // core, next
        const float ox = cx + outerR * prevCos, oy = cy + outerR * prevSin;  // outer, previous
        const float px = cx + outerR * c,       py = cy + outerR * sn;       // outer, next

        emitClippedTrianglePx(
            batch,
            cx, cy,
            ax, ay,
            bx, by,
            clip,
            viewportW, viewportH,
            r, g, b
        );
        emitClippedTrianglePx(
            batch,
            ax, ay,
            ox, oy,
            px, py,
            clip,
            viewportW, viewportH,
            r, g, b,
            1.0f, 0.0f, 0.0f
        );
        emitClippedTrianglePx(
            batch,
            ax, ay,
            px, py,
            bx, by,
            clip,
            viewportW, viewportH,
            r, g, b,
            1.0f, 0.0f, 1.0f
        );

        prevCos = c; prevSin = sn;
    }
}

// Line with soft 1px long edges (the two ends stay square).
inline void emitClippedLinePx(
    QuadBatch& batch, float x0, float y0, float x1, float y1, float thicknessPx,
    RectPx clip, int viewportW, int viewportH,
    float r, float g, float b, float featherPx = 1.0f
) noexcept {
    const float lx = x1 - x0, ly = y1 - y0;
    const float len = std::sqrt(lx * lx + ly * ly);
    if (len < 0.001f) return;

    const float nx = -ly / len, ny = lx / len;
    const float coreHalf = std::max(0.0f, thicknessPx * 0.5f - featherPx * 0.5f);
    const float outerHalf = coreHalf + featherPx;
    auto pt = [&](float x, float y, float half) noexcept { return std::pair<float, float>{x + nx * half, y + ny * half}; };

    for (int side = -1; side <= 1; side += 2) {
        const float sg = static_cast<float>(side);
        const auto c0 = pt(x0, y0, sg * coreHalf),  c1 = pt(x1, y1, sg * coreHalf);
        const auto o0 = pt(x0, y0, sg * outerHalf), o1 = pt(x1, y1, sg * outerHalf);
        emitClippedTrianglePx(batch, c0.first, c0.second, o0.first, o0.second, o1.first, o1.second, clip, viewportW, viewportH, r, g, b, 1.0f, 0.0f, 0.0f);
        emitClippedTrianglePx(batch, c0.first, c0.second, o1.first, o1.second, c1.first, c1.second, clip, viewportW, viewportH, r, g, b, 1.0f, 0.0f, 1.0f);
    }

    const auto a0 = pt(x0, y0, -coreHalf), a1 = pt(x0, y0, coreHalf);
    const auto b0 = pt(x1, y1, -coreHalf), b1 = pt(x1, y1, coreHalf);
    emitClippedTrianglePx(batch, a0.first, a0.second, a1.first, a1.second, b1.first, b1.second, clip, viewportW, viewportH, r, g, b);
    emitClippedTrianglePx(batch, a0.first, a0.second, b1.first, b1.second, b0.first, b0.second, clip, viewportW, viewportH, r, g, b);
}

inline void drawKnobPx(
    QuadBatch& batch,
    RectPx bounds,
    int viewportW,
    int viewportH,
    float norm01,
    float bodyR, float bodyG, float bodyB,
    float indicatorR, float indicatorG, float indicatorB
) noexcept {
    if (viewportW <= 0 || viewportH <= 0 || bounds.w <= 1.0f || bounds.h <= 1.0f) {
        return;
    }

    const RectPx box = snapRectPx(bounds, viewportW, viewportH);
    const float cx = box.x + box.w * 0.5f;
    const float cy = box.y + box.h * 0.5f;
    const float radiusPx = std::max(2.0f, 0.5f * std::min(box.w, box.h) - 1.0f);

    // Outer/main knob disc
    addCirclePx(batch, cx, cy, radiusPx, viewportW, viewportH, bodyR, bodyG, bodyB);

    // Optional subtle inner cap contrast
    if (radiusPx >= 5.0f) {
        addCirclePx(
            batch,
            cx,
            cy,
            radiusPx * 0.72f,
            viewportW,
            viewportH,
            std::min(1.0f, bodyR * 1.12f),
            std::min(1.0f, bodyG * 1.12f),
            std::min(1.0f, bodyB * 1.12f)
        );
    }

    // Angle sweep: e.g. -135 deg (start) to +135 deg (end), 0 = top-ish / sweep clockwise
    constexpr float kPi = 3.14159265358979323846f;
    const float t = std::clamp(norm01, 0.0f, 1.0f);
    const float startAngle = -0.75f * kPi; // -135 deg
    const float sweepAngle = 1.50f * kPi;  // 270 deg total travel
    const float angle = startAngle + t * sweepAngle;

    // In top-down pixel Y (+y is down): sin(angle) is Y, cos(angle) is X
    // Offset so -pi/2 is straight up (12 o'clock)
    const float pointerDist = radiusPx * 0.62f;
    const float px = cx + std::sin(angle) * pointerDist;
    const float py = cy - std::cos(angle) * pointerDist;
    const float dotRadius = std::max(1.5f, radiusPx * 0.18f);

    addCirclePx(
        batch,
        px,
        py,
        dotRadius,
        viewportW,
        viewportH,
        indicatorR,
        indicatorG,
        indicatorB
    );
}

// RAII scissor guard: flushes pending quads before applying and before restoring.
class ScissorGuard {
public:
    using GlEnableFn = void(APIENTRY*)(GLenum);
    using GlDisableFn = void(APIENTRY*)(GLenum);
    using GlScissorFn = void(APIENTRY*)(GLint, GLint, GLsizei, GLsizei);

    ScissorGuard(
        QuadBatch& batch,
        RectPx regionPx,
        int viewportW,
        int viewportH,
        GlEnableFn glEnableFn,
        GlDisableFn glDisableFn,
        GlScissorFn glScissorFn
    ) noexcept
        : batch_(batch),
          glEnableFn_(glEnableFn),
          glDisableFn_(glDisableFn),
          glScissorFn_(glScissorFn),
          active_(false) {
        batch_.flush();

        const RectPx clamped = sanitizeRectPx(regionPx, viewportW, viewportH);
        const GLint sx = static_cast<GLint>(std::floor(clamped.x));
        const GLint sw = static_cast<GLint>(std::floor(clamped.w));
        const GLint sh = static_cast<GLint>(std::floor(clamped.h));
        const GLint sy = static_cast<GLint>(
            std::floor(static_cast<float>(viewportH) - (clamped.y + clamped.h))
        );

        if (glEnableFn_ && glScissorFn_ && sw > 0 && sh > 0) {
            glEnableFn_(GL_SCISSOR_TEST);
            glScissorFn_(sx, sy, sw, sh);
            active_ = true;
        }
    }

    ~ScissorGuard() noexcept {
        batch_.flush();
        if (active_ && glDisableFn_) {
            glDisableFn_(GL_SCISSOR_TEST);
        }
    }

    ScissorGuard(const ScissorGuard&) = delete;
    ScissorGuard& operator=(const ScissorGuard&) = delete;

private:
    QuadBatch& batch_;
    GlEnableFn glEnableFn_{nullptr};
    GlDisableFn glDisableFn_{nullptr};
    GlScissorFn glScissorFn_{nullptr};
    bool active_{false};
};

template <typename DrawFn>
void drawClippedRegion(
    QuadBatch& batch,
    RectPx regionPx,
    int viewportW,
    int viewportH,
    ScissorGuard::GlEnableFn glEnableFn,
    ScissorGuard::GlDisableFn glDisableFn,
    ScissorGuard::GlScissorFn glScissorFn,
    DrawFn&& drawInside
) {
    // ScissorGuard flushes prior quads on entry and flushes region quads on exit.
    const ScissorGuard guard(
        batch,
        regionPx,
        viewportW,
        viewportH,
        glEnableFn,
        glDisableFn,
        glScissorFn
    );

    batch.begin();
    drawInside(batch);
}

struct MouseInputState {
    float x{0.0f};
    float y{0.0f};
    bool leftDown{false};
    bool leftPressed{false};
    bool leftReleased{false};
    float wheelX{0.0f};   // > 0 means scroll right
    float wheelY{0.0f};   // > 0 means scroll up
    bool scrubbingTimeline{false};
    bool rightPressed{false};   // right button went down this frame
    bool deletePressed{false};  // Delete/Backspace went down this frame
    bool ctrlHeld{false};       // Ctrl currently held
    bool shiftHeld{false};      // Shift currently held
    bool leftDoubleClicked{false};
    bool copyPressed{false};       // Ctrl+C went down this frame
    bool cutPressed{false};        // Ctrl+X
    bool pastePressed{false};      // Ctrl+V
    bool selectAllPressed{false};  // Ctrl+A
    bool deselectPressed{false};   // Ctrl+Shift+A
    // Arrow keys and Enter for menus. Unlike leftKey/rightKey/enterKey these are set even when no
    // text box is being edited; Up and Down also repeat while held.
    bool menuUp{false};
    bool menuDown{false};
    bool menuLeft{false};
    bool menuRight{false};
    bool menuEnter{false};
    bool toggleLeftPressed{false};    // F1
    bool toggleBottomPressed{false};  // F2
    bool toggleRightPressed{false};   // F3
    bool windowLeftPressed{false};    // Shift+F1 (side panels have no OS window yet)
    bool windowBottomPressed{false};  // Shift+F2: the shown bottom tab in its own OS window
    bool windowRightPressed{false};   // Shift+F3
    bool undoPressed{false};       // Ctrl+Z
    bool savePressed{false};       // Ctrl+S
    bool saveAsPressed{false};     // Ctrl+Shift+S
    bool openPressed{false};       // Ctrl+O
    bool redoPressed{false};       // Ctrl+Shift+Z or Ctrl+Y
    bool splitPressed{false};      // S
    bool duplicatePressed{false};  // Ctrl+D: duplicate. A MIDI clip gets its own copy of the notes.
    bool duplicateSharedPressed{false};  // Ctrl+Shift+D: a MIDI clip's copy shares the notes
    bool makeUniquePressed{false};       // U: give a shared MIDI clip its own copy of the notes
    bool zoomInPressed{false};           // Ctrl+= / Ctrl+Plus: timeline zoom in (repeats while held)
    bool zoomOutPressed{false};          // Ctrl+-: timeline zoom out (repeats while held)
    bool zoomResetPressed{false};        // Ctrl+0: timeline zoom back to the default

    // The computer keyboard as a piano (UiWindow::setPianoKeys): the keys that went down (+index+1) or up (-index-1)
    // this frame, in order, and the octave change asked for with the Left / Right arrow.
    std::int8_t pianoKeys[16]{};
    int pianoKeyCount{0};
    int pianoOctave{0};
    int pianoPedal{0};   // the Tab key as the sustain pedal: +1 went down, -1 came up this frame (the last change), 0 no change

    // Typing, for text boxes. Only filled while text input is on (UiWindow::setTextInput).
    char text[32]{};               // characters typed this frame, UTF-8, NUL-terminated
    bool backspaceKey{false};      // these repeat while the key is held
    bool deleteKey{false};
    bool leftKey{false};
    bool rightKey{false};
    bool homeKey{false};
    bool endKey{false};
    bool enterKey{false};
};

// Converts a mouse X inside `scrubRect` into a beat position clamped to [0, maxBeats].
[[nodiscard]] inline double computeScrubBeat(
    RectPx scrubRect,
    float mouseX,
    float scrollBeats,
    double beatsPerPixel,
    double maxBeats
) noexcept {
    if (scrubRect.w <= 0.0f || beatsPerPixel <= 0.0) return 0.0;
    const float clampedX = std::clamp(mouseX, scrubRect.x, scrubRect.x + scrubRect.w);
    const double localPx = static_cast<double>(clampedX - scrubRect.x);
    const double beat = static_cast<double>(std::max(0.0f, scrollBeats)) + (localPx * beatsPerPixel);
    return std::clamp(beat, 0.0, std::max(0.0, maxBeats));
}

} // namespace aura::ui

#include "ui/Icons.hpp"
#include "ui/QuadBatch.hpp"

#include <algorithm>
#include <cmath>

namespace aura::ui {

    namespace {

        bool isValidSlot(RectPx slot, int viewportW, int viewportH) noexcept {
            return viewportW > 0 && viewportH > 0 && slot.w > 1.0f && slot.h > 1.0f;
        }

    } // namespace

    void drawPlayIcon(
        QuadBatch& batch,
        RectPx slot,
        int viewportW,
        int viewportH,
        IconStyle style
    ) noexcept {
        if (!isValidSlot(slot, viewportW, viewportH)) return;

        const float iconSize = std::clamp(std::min(slot.w, slot.h) * 0.46f, 6.0f, 16.0f);
        const float cx = slot.x + slot.w * 0.5f;
        const float cy = slot.y + slot.h * 0.5f;

        // Slight optical right shift so a right-pointing triangle looks visually centered.
        const float leftPx = std::round(cx - iconSize * 0.42f);
        const float rightPx = std::round(cx + iconSize * 0.58f);
        const float topPx = std::round(cy - iconSize * 0.5f);
        const float bottomPx = std::round(cy + iconSize * 0.5f);

        // Three corners in NDC: top-left, bottom-left, right tip at vertical midpoint.
        const float spanH = std::max(1.0f, bottomPx - topPx);
        const RectNdc vSpan = toNdc(RectPx{leftPx, topPx, 1.0f, spanH}, viewportW, viewportH);
        const RectNdc hLeft = toNdc(RectPx{leftPx, topPx, 1.0f, 1.0f}, viewportW, viewportH);
        const RectNdc hRight = toNdc(RectPx{rightPx, topPx, 1.0f, 1.0f}, viewportW, viewportH);

        const float midY = 0.5f * (vSpan.top + vSpan.bottom);
        batch.addTriangle(
            hLeft.left, vSpan.top,
            hLeft.left, vSpan.bottom,
            hRight.left, midY,
            style.r, style.g, style.b
        );
    }

    void drawPauseIcon(
        QuadBatch& batch,
        RectPx slot,
        int viewportW,
        int viewportH,
        IconStyle style
    ) noexcept {
        if (!isValidSlot(slot, viewportW, viewportH)) return;

        const float iconH = std::round(std::clamp(std::min(slot.w, slot.h) * 0.46f, 6.0f, 16.0f));
        const float barW = std::max(2.0f, std::round(iconH * 0.28f));
        const float gap = std::max(2.0f, std::round(iconH * 0.24f));
        const float totalW = barW * 2.0f + gap;

        const float startX = std::round(slot.x + (slot.w - totalW) * 0.5f);
        const float topY = std::round(slot.y + (slot.h - iconH) * 0.5f);

        addRectPx(
            batch,
            snapRectPx(RectPx{startX, topY, barW, iconH}, viewportW, viewportH),
            viewportW,
            viewportH,
            style.r,
            style.g,
            style.b
        );
        addRectPx(
            batch,
            snapRectPx(RectPx{startX + barW + gap, topY, barW, iconH}, viewportW, viewportH),
            viewportW,
            viewportH,
            style.r,
            style.g,
            style.b
        );
    }

    void drawStopIcon(
        QuadBatch& batch,
        RectPx slot,
        int viewportW,
        int viewportH,
        IconStyle style
    ) noexcept {
        if (!isValidSlot(slot, viewportW, viewportH)) return;

        const float side = std::round(std::clamp(std::min(slot.w, slot.h) * 0.44f, 6.0f, 15.0f));
        const float x = std::round(slot.x + (slot.w - side) * 0.5f);
        const float y = std::round(slot.y + (slot.h - side) * 0.5f);

        addRectPx(
            batch,
            snapRectPx(RectPx{x, y, side, side}, viewportW, viewportH),
            viewportW,
            viewportH,
            style.r,
            style.g,
            style.b
        );
    }

} // namespace aura::ui

#include "ui/MixerWidget.hpp"
#include "ui/QuadBatch.hpp"
#include "ui/Layout2D.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace aura::ui {

namespace {

float sanitizePeak(float v) noexcept {
    if (!std::isfinite(v) || v <= 0.0f) return 0.0f;
    return std::min(v, 1.5f);
}

void setVerticalMeterColor(float peak, float& r, float& g, float& b) noexcept {
    if (peak >= 0.90f) {
        r = 0.78f; g = 0.22f; b = 0.20f; // Near clip / 0 dBFS
    } else if (peak >= 0.70f) {
        r = 0.84f; g = 0.62f; b = 0.14f; // Hot zone
    } else {
        r = 0.24f; g = 0.58f; b = 0.38f; // Nominal zone
    }
}

void drawVerticalMeterBar(
    QuadBatch& batch,
    RectPx barRect,
    float peak,
    int viewportW,
    int viewportH
) noexcept {
    if (barRect.w <= 1.0f || barRect.h <= 1.0f) return;

    addRectPxSafe(batch, barRect, viewportW, viewportH, 0.18f, 0.19f, 0.22f, 2);

    const float clamped = std::clamp(sanitizePeak(peak), 0.0f, 1.0f);
    const float fillH = barRect.h * clamped;
    if (fillH > 0.5f) {
        float r = 0.24f;
        float g = 0.58f;
        float b = 0.38f;
        setVerticalMeterColor(clamped, r, g, b);

        const RectPx fillRect{
            barRect.x,
            barRect.y + (barRect.h - fillH),
            barRect.w,
            fillH
        };
        addRectPxSafe(batch, fillRect, viewportW, viewportH, r, g, b, 1);
    }
}

} // namespace

void MixerWidget::render(
    QuadBatch& batch,
    const UiSnapshot& snapshot,
    RectPx bounds,
    int viewportW,
    int viewportH,
    ScissorGuard::GlEnableFn glEnableFn,
    ScissorGuard::GlDisableFn glDisableFn,
    ScissorGuard::GlScissorFn glScissorFn
) const noexcept {
    if (viewportW <= 0 || viewportH <= 0 || bounds.w <= 0.0f || bounds.h <= 0.0f) return;

    const std::size_t visibleTracks = std::min(snapshot.trackCount, kMaxSnapshotTracks);

    drawClippedRegion(
        batch,
        bounds,
        viewportW,
        viewportH,
        glEnableFn,
        glDisableFn,
        glScissorFn,
        [&](QuadBatch& clippedBatch) noexcept {
            addRectPxSafe(clippedBatch, bounds, viewportW, viewportH, 0.12f, 0.13f, 0.16f);
            if (visibleTracks == 0 || bounds.w <= 8.0f || bounds.h <= 12.0f) return;

            const float padX = 6.0f;
            const float padY = 6.0f;
            const float stripGap = 4.0f;
            const float usableW = std::max(0.0f, bounds.w - 2.0f * padX);
            const float usableH = std::max(0.0f, bounds.h - 2.0f * padY);
            const float totalGaps = stripGap * static_cast<float>(visibleTracks - 1);
            const float stripW = usableW > totalGaps
                ? (usableW - totalGaps) / static_cast<float>(visibleTracks)
                : 0.0f;

            if (stripW >= 6.0f && usableH > 4.0f) {
                const float chGap = 2.0f;
                const float chW = std::max(1.0f, (stripW - chGap) * 0.5f);
                const float meterY = bounds.y + padY;

                for (std::size_t i = 0; i < visibleTracks; ++i) {
                    const float stripX = bounds.x + padX + static_cast<float>(i) * (stripW + stripGap);
                    drawVerticalMeterBar(
                        clippedBatch,
                        RectPx{stripX, meterY, chW, usableH},
                        snapshot.tracks[i].peakLeft,
                        viewportW,
                        viewportH
                    );
                    drawVerticalMeterBar(
                        clippedBatch,
                        RectPx{stripX + chW + chGap, meterY, chW, usableH},
                        snapshot.tracks[i].peakRight,
                        viewportW,
                        viewportH
                    );
                }
            }

            emitRectOutlinePx(
                clippedBatch,
                bounds,
                viewportW,
                viewportH,
                1.0f,
                0.24f, 0.27f, 0.32f
            );
        }
    );
}

} // namespace aura::ui

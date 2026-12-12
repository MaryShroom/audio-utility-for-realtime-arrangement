#include "ui/TimelineWidget.hpp"
#include "ui/QuadBatch.hpp"
#include "ui/Layout2D.hpp"

#include <algorithm>
#include <cmath>

namespace aura::ui {

bool TimelineWidget::hasScrubStrip(RectPx timelineBounds) noexcept {
    return timelineBounds.w > (2.0f * kPadX) && timelineBounds.h > (kLaneHeight + kTopYOffset);
}

RectPx TimelineWidget::scrubStripRect(RectPx timelineBounds) noexcept {
    return RectPx{
        timelineBounds.x + kPadX,
        timelineBounds.y + kTopYOffset,
        std::max(0.0f, timelineBounds.w - (2.0f * kPadX)),
        kScrubStripHeight,
    };
}

void TimelineWidget::render(
    QuadBatch& batch,
    const UiSnapshot& snapshot,
    const MouseInputState& mouse,
    RectPx bounds,
    int viewportW,
    int viewportH,
    ScissorGuard::GlEnableFn glEnableFn,
    ScissorGuard::GlDisableFn glDisableFn,
    ScissorGuard::GlScissorFn glScissorFn
) const noexcept {
    if (viewportW <= 0 || viewportH <= 0 || bounds.w <= 0.0f || bounds.h <= 0.0f) return;

    drawClippedRegion(
        batch,
        bounds,
        viewportW,
        viewportH,
        glEnableFn,
        glDisableFn,
        glScissorFn,
        [&](QuadBatch& clippedBatch) noexcept {
            addRectPxSafe(clippedBatch, bounds, viewportW, viewportH, 0.13f, 0.15f, 0.18f);

            if (hasScrubStrip(bounds)) {
                const RectPx strip = scrubStripRect(bounds);
                const float stripShade = mouse.scrubbingTimeline ? 0.34f
                    : (pointInRect(strip, mouse.x, mouse.y) ? 0.27f : 0.21f);
                addRectPxSafe(
                    clippedBatch,
                    strip,
                    viewportW,
                    viewportH,
                    stripShade,
                    stripShade,
                    stripShade + 0.03f
                );

                const double pxPerBeat = 1.0 / kBeatsPerPixel;
                const float playheadRelX = static_cast<float>(
                    std::max(0.0, snapshot.songPosBeats) * pxPerBeat
                );
                const float maxRelX = std::max(0.0f, strip.w - 2.0f);
                const float playheadX = strip.x + std::clamp(playheadRelX, 0.0f, maxRelX);

                addRectPxSafe(
                    clippedBatch,
                    RectPx{playheadX, bounds.y + 4.0f, 2.0f, std::max(0.0f, bounds.h - 8.0f)},
                    viewportW,
                    viewportH,
                    mouse.scrubbingTimeline ? 0.95f : 0.85f,
                    mouse.scrubbingTimeline ? 0.55f : 0.78f,
                    mouse.scrubbingTimeline ? 0.20f : 0.30f
                );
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

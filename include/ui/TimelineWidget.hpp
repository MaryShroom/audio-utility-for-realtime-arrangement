#pragma once

#include "ui/Layout2D.hpp"
#include "ui/UiSnapshot.hpp"

namespace aura::ui {

class QuadBatch;

class TimelineWidget {
public:
    static constexpr double kBeatsPerPixel = 0.05; // 20 px per beat
    static constexpr float kLaneHeight = 28.0f;
    static constexpr float kScrubStripHeight = 18.0f;
    static constexpr float kPadX = 8.0f;
    static constexpr float kTopYOffset = 8.0f;

    [[nodiscard]] static bool hasScrubStrip(RectPx timelineBounds) noexcept;
    [[nodiscard]] static RectPx scrubStripRect(RectPx timelineBounds) noexcept;

    void render(
        QuadBatch& batch,
        const UiSnapshot& snapshot,
        const MouseInputState& mouse,
        RectPx bounds,
        int viewportW,
        int viewportH,
        ScissorGuard::GlEnableFn glEnableFn,
        ScissorGuard::GlDisableFn glDisableFn,
        ScissorGuard::GlScissorFn glScissorFn
    ) const noexcept;
};

} // namespace aura::ui

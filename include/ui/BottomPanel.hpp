#pragma once

#include "ui/Layout2D.hpp"
#include "ui/FontAtlas.hpp"
#include "ui/TextDraw.hpp"
#include "ui/PianoRollState.hpp"

#include <cstdint>
#include <vector>

namespace aura::ui {

class QuadBatch;

struct BottomPanelState {
    enum class Tab : std::uint8_t { Mixer, PianoRoll };
    Tab tab{Tab::Mixer};
};

// The tab strip above the bottom workspace (MIXER / PIANO ROLL) plus the snap buttons.
class BottomPanel {
public:
    static constexpr float kTabH = 22.0f;

    // Where the active tab's content goes (the panel minus the tab strip).
    [[nodiscard]] static RectPx contentRect(RectPx panel) noexcept {
        return RectPx{panel.x, panel.y + kTabH, panel.w, panel.h > kTabH ? panel.h - kTabH : 0.0f};
    }

    static void update(
        BottomPanelState& state,
        PianoRollState& roll,
        const MouseInputState& mouse,
        RectPx panel
    ) noexcept;

    void renderTabBar(
        QuadBatch& batch,
        const BottomPanelState& state,
        const PianoRollState& roll,
        const FontAtlas& font,
        std::vector<GlyphQuadPx>& glyphScratch,
        RectPx panel,
        int viewportW,
        int viewportH,
        ScissorGuard::GlEnableFn glEnableFn,
        ScissorGuard::GlDisableFn glDisableFn,
        ScissorGuard::GlScissorFn glScissorFn
    ) const noexcept;
};

} // namespace aura::ui

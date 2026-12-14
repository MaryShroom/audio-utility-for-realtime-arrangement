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
    bool collapsed{false};
    float customHeightPx{0.0f};
    bool resizing{false};
    float resizeStartY{0.0f};
    float resizeStartHeight{0.0f};
};

// The tab strip above the bottom workspace (MIXER / PIANO ROLL) plus snap and collapse controls.
class BottomPanel {
public:
    static constexpr float kTabH = 22.0f;

    // Where the active tab's content goes (the panel minus the tab strip, or empty when collapsed).
    [[nodiscard]] static RectPx contentRect(RectPx panel, bool collapsed = false) noexcept {
        if (collapsed || panel.h <= kTabH) {
            return RectPx{panel.x, panel.y + kTabH, panel.w, 0.0f};
        }
        return RectPx{panel.x, panel.y + kTabH, panel.w, panel.h - kTabH};
    }

    static void update(
        BottomPanelState& state,
        PianoRollState& roll,
        const MouseInputState& mouse,
        RectPx panel,
        RectPx resizeHandle = RectPx{},
        float minPanelH = 0.0f,
        float maxPanelH = 0.0f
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

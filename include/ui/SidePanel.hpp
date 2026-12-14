#pragma once

#include "ui/Layout2D.hpp"
#include "ui/FontAtlas.hpp"
#include "ui/TextDraw.hpp"

#include <vector>
#include <cstdint>

namespace aura::ui {

class QuadBatch;

struct SidePanelState {
    bool collapsed{false};
    float customWidthPx{0.0f};
    bool resizing{false};
    float resizeStartX{0.0f};
    float resizeStartWidth{0.0f};
};

// Empty resizable/collapsible side panel header + empty body frame ready for future widgets.
class SidePanel {
public:
    static constexpr float kHeaderH = 22.0f;

    // Which edge of the window the panel is docked to; decides the chevron direction.
    enum class Side : std::uint8_t { Left, Right };

    constexpr explicit SidePanel(Side side = Side::Left) noexcept : side_(side) {}

    [[nodiscard]] static RectPx contentRect(RectPx panel, bool collapsed = false) noexcept {
        if (collapsed || panel.h <= kHeaderH) {
            return RectPx{panel.x, panel.y + kHeaderH, panel.w, 0.0f};
        }
        return RectPx{panel.x, panel.y + kHeaderH, panel.w, panel.h - kHeaderH};
    }

    static void update(
        SidePanelState& state,
        const MouseInputState& mouse,
        RectPx panel,
        RectPx resizeHandle = RectPx{},
        float minPanelW = 0.0f,
        float maxPanelW = 0.0f
    ) noexcept;

    void render(
        QuadBatch& batch,
        const SidePanelState& state,
        const char* title,
        const FontAtlas& font,
        std::vector<GlyphQuadPx>& glyphScratch,
        RectPx panel,
        int viewportW,
        int viewportH,
        ScissorGuard::GlEnableFn glEnableFn,
        ScissorGuard::GlDisableFn glDisableFn,
        ScissorGuard::GlScissorFn glScissorFn
    ) const noexcept;

private:
    Side side_{Side::Left};

};

} // namespace aura::ui

#pragma once

#include "ui/Layout2D.hpp"
#include "ui/FontAtlas.hpp"
#include "ui/IconAtlas.hpp"
#include "ui/TextDraw.hpp"
#include "ui/PianoRollState.hpp"

#include <algorithm>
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

    // Floating: the panel leaves the bottom of the window and sits on top of it, with its own
    // title bar. The timeline then uses the whole height.
    bool floating{false};
    RectPx floatRect{};   // where it floats (w == 0: not placed yet, it starts near the bottom)
    enum class FloatDrag : std::uint8_t { None, Move, Resize };
    FloatDrag floatDrag{FloatDrag::None};
    float floatDragStartX{0.0f};
    float floatDragStartY{0.0f};
    RectPx floatDragStartRect{};
};

// The tab strip above the bottom workspace (MIXER / PIANO ROLL) plus snap and collapse controls.
class BottomPanel {
public:
    static constexpr float kTabH = 18.0f;
    // Space between the tab buttons and the body box (last row is the body's top border).
    static constexpr float kBodyGap = 4.0f;

    // Floating panel
    static constexpr float kFloatTitleH = 18.0f;
    static constexpr float kFloatMinW = 400.0f;
    static constexpr float kFloatMinH = 170.0f;
    static constexpr float kFloatEdge = 6.0f;   // the right and bottom edges resize

    // Where the floating panel is: placed on first use and always kept inside the window.
    [[nodiscard]] static RectPx floatingRect(const BottomPanelState& state, int viewportW, int viewportH) noexcept;

    static constexpr float kFloatBorder = 2.0f;   // the border drawn in renderFloatingFrame
    static constexpr float kFloatPad = 2.0f;      // gap between the border and the tabs / body

    // The part under the title bar: the tab strip and the body, laid out like the docked panel,
    // kept off the border by kFloatPad.
    [[nodiscard]] static RectPx floatingTabRect(RectPx frame) noexcept {
        const float inset = kFloatBorder + kFloatPad;
        const float top = kFloatTitleH + kFloatPad;
        return RectPx{
            frame.x + inset,
            frame.y + top,
            std::max(0.0f, frame.w - 2.0f * inset),
            std::max(0.0f, frame.h - top - inset)};
    }

    // Title bar drag, edge resize and the DOCK button. Returns true while the floating panel owns
    // the mouse (a press on its title bar or edge, a drag in progress, the DOCK click): the
    // widgets inside it should not see that mouse.
    static bool updateFloating(
        BottomPanelState& state,
        const MouseInputState& mouse,
        int viewportW,
        int viewportH
    ) noexcept;

    void renderFloatingFrame(
        QuadBatch& batch,
        const BottomPanelState& state,
        const FontAtlas& font,
        const IconAtlas& icons,
        std::vector<GlyphQuadPx>& glyphScratch,
        RectPx frame,
        int viewportW,
        int viewportH,
        ScissorGuard::GlEnableFn glEnableFn,
        ScissorGuard::GlDisableFn glDisableFn,
        ScissorGuard::GlScissorFn glScissorFn,
        bool borderOnly = false   // true: only the 2 px border, drawn last so the body cannot cover it
    ) const noexcept;

    [[nodiscard]] static RectPx contentRect(RectPx panel, bool collapsed = false) noexcept {
        if (collapsed || panel.h <= kTabH + kBodyGap) {
            return RectPx{panel.x, panel.y + kTabH, panel.w, 0.0f};
        }
        return RectPx{panel.x, panel.y + kTabH + kBodyGap, panel.w, panel.h - kTabH - kBodyGap};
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
        const IconAtlas& icons,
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

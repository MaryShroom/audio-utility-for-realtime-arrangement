#pragma once

#include "ui/Layout2D.hpp"
#include "ui/FontAtlas.hpp"
#include "ui/IconAtlas.hpp"
#include "ui/TextDraw.hpp"

#include <algorithm>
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

    // Floating: the panel leaves the side of the window and sits on top of it with its own title
    // bar. The timeline then takes the room it left.
    bool floating{false};
    RectPx floatRect{};   // w == 0: not placed yet, it starts near its own side
    enum class FloatDrag : std::uint8_t { None, Move, Resize };
    FloatDrag floatDrag{FloatDrag::None};
    bool lastPressOnTitle{false};   // the press before this one was on the title bar (a double-click must be two title clicks)
    std::uint8_t floatEdges{0};   // while resizing: which edges are being dragged (floatresize::k...)
    float floatDragStartX{0.0f};
    float floatDragStartY{0.0f};
    RectPx floatDragStartRect{};
};

// Resizable, collapsible, floatable side panel frame; the browser and the inspector draw inside it.
class SidePanel {
public:
    static constexpr float kHeaderH = 22.0f;

    // Which edge of the window the panel is docked to; decides the chevron direction.
    enum class Side : std::uint8_t { Left, Right };

    constexpr explicit SidePanel(Side side = Side::Left) noexcept : side_(side) {}

    // Floating panel (same look and rules as the floating bottom panel)
    static constexpr float kFloatTitleH = 18.0f;
    static constexpr float kFloatMinW = 240.0f;   // room for the browser's three tabs and a line of text
    static constexpr float kFloatMinH = 220.0f;
    static constexpr float kFloatEdge = 6.0f;   // all four edges and corners resize (see FloatResize.hpp)
    static constexpr float kFloatBorder = 2.0f;
    static constexpr float kFloatPad = 2.0f;

    // Where the floating panel is: placed on first use and always kept inside the window.
    [[nodiscard]] static RectPx floatingRect(const SidePanelState& state, Side side, int viewportW, int viewportH) noexcept;

    // The room inside the border and under the title bar, for the panel's own widgets.
    [[nodiscard]] static RectPx floatingBodyRect(RectPx frame) noexcept {
        const float inset = kFloatBorder + kFloatPad;
        const float top = kFloatTitleH + kFloatPad;
        return RectPx{
            frame.x + inset,
            frame.y + top,
            std::max(0.0f, frame.w - 2.0f * inset),
            std::max(0.0f, frame.h - top - inset)};
    }

    // Title bar drag, edge resize, the DOCK button. True while the floating panel owns the mouse.
    static bool updateFloating(
        SidePanelState& state,
        Side side,
        const MouseInputState& mouse,
        int viewportW,
        int viewportH
    ) noexcept;

    void renderFloating(
        QuadBatch& batch,
        const SidePanelState& state,
        const char* title,
        const FontAtlas& font,
        const IconAtlas& icons,
        std::vector<GlyphQuadPx>& glyphScratch,
        RectPx frame,
        int viewportW,
        int viewportH,
        ScissorGuard::GlEnableFn glEnableFn,
        ScissorGuard::GlDisableFn glDisableFn,
        ScissorGuard::GlScissorFn glScissorFn,
        bool borderOnly = false   // true: only the 2 px border, drawn last
    ) const noexcept;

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
        const IconAtlas& icons,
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

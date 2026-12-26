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
    // The FX tab is docked only: it has no floater (kTabCount counts the tabs that can float).
    enum class Tab : std::uint8_t { Mixer, PianoRoll, Fx };
    static constexpr int kTabCount = 2;     // tabs that can pop out: Mixer, PianoRoll
    static constexpr int kStripCount = 3;   // tabs in the strip: those two and Fx
    [[nodiscard]] static constexpr int index(Tab t) noexcept { return static_cast<int>(t); }
    [[nodiscard]] static constexpr Tab tabAt(int i) noexcept { return i == 0 ? Tab::Mixer : i == 1 ? Tab::PianoRoll : Tab::Fx; }
    [[nodiscard]] static constexpr bool canFloat(Tab t) noexcept { return t != Tab::Fx; }

    Tab tab{Tab::Mixer};   // the docked tab that is showing (always one that is not floating)
    bool collapsed{false};
    float customHeightPx{0.0f};
    bool resizing{false};
    float resizeStartY{0.0f};
    float resizeStartHeight{0.0f};

    // Floating: a tab can leave the docked strip and sit on top of the window as its own panel, with
    // its own title bar. The docked panel keeps the tabs that are left; with none left it goes away
    // and the timeline uses the whole height.
    enum class FloatDrag : std::uint8_t { None, Move, Resize };
    struct Floater {
        bool floating{false};
        bool osWindow{false};   // floating = true, but the tab lives in its own OS window: no in-app frame is drawn or updated
        RectPx rect{};   // where it floats (w == 0: not placed yet)
        FloatDrag drag{FloatDrag::None};
        bool lastPressOnTitle{false};   // the press before this one was on the title bar (a double-click must be two title clicks)
        std::uint8_t edges{0};   // while resizing: which edges are being dragged (floatresize::k...)
        float dragStartX{0.0f};
        float dragStartY{0.0f};
        RectPx dragStartRect{};
    };
    // Set by the pop-out-to-window button; UiMain takes it (Shift+F2 does the same from the keyboard).
    bool windowRequested{false};   // from the strip button: the shown docked tab
    int windowTab{-1};             // from a floating title bar: that tab (a tabAt() index), -1 = none
    Floater floaters[kTabCount]{};
    Tab floatTop{Tab::PianoRoll};   // which floating panel is drawn on top (the last one clicked)

    // A docked tab button that is held down: dragging it away pops that tab out.
    bool pressWasCollapsed{false};   // the panel was folded when the tab button went down (a drag-out puts that back)
    int pressedTab{-1};
    float pressX{0.0f};
    float pressY{0.0f};

    [[nodiscard]] Floater& floater(Tab t) noexcept { return floaters[index(t)]; }
    [[nodiscard]] const Floater& floater(Tab t) const noexcept { return floaters[index(t)]; }
    [[nodiscard]] bool isFloating(Tab t) const noexcept { return canFloat(t) && floater(t).floating; }
    // Floating as an in-app frame (not in an OS window): the ones that are drawn, moved and resized here.
    [[nodiscard]] bool isFloatingInApp(Tab t) const noexcept { return canFloat(t) && floater(t).floating && !floater(t).osWindow; }
    [[nodiscard]] bool anyFloating() const noexcept { return floaters[0].floating || floaters[1].floating; }
    [[nodiscard]] bool allFloating() const noexcept { return floaters[0].floating && floaters[1].floating; }
    [[nodiscard]] bool anyFloatDrag() const noexcept {
        return floaters[0].drag != FloatDrag::None || floaters[1].drag != FloatDrag::None;
    }

    // Floating panels from the back to the front (the last one clicked is in front).
    [[nodiscard]] Tab backTab() const noexcept { return floatTop == Tab::Mixer ? Tab::PianoRoll : Tab::Mixer; }

    // The docked tab must be one that is docked.
    void keepDockedTabValid() noexcept {
        if (isFloating(tab) && !allFloating()) tab = isFloating(Tab::Mixer) ? Tab::PianoRoll : Tab::Mixer;
    }
    void dock(Tab t) noexcept {
        if (!canFloat(t)) { tab = t; collapsed = false; return; }
        floater(t).floating = false;
        floater(t).osWindow = false;
        floater(t).drag = FloatDrag::None;
        tab = t;
        collapsed = false;
    }
    void dockAll() noexcept {
        for (Floater& f : floaters) {
            if (f.osWindow) continue;   // a tab in its own OS window comes back by closing that window (F4)
            f.floating = false;
            f.drag = FloatDrag::None;
        }
        collapsed = false;
    }
    void popOut(Tab t) noexcept {
        if (!canFloat(t)) return;
        floater(t).floating = true;
        floatTop = t;   // `collapsed` is left alone: a folded panel stays folded when a tab pops out
        keepDockedTabValid();
    }
};

// The tab strip above the bottom workspace (MIXER / PIANO ROLL / FX) plus snap and collapse controls.
class BottomPanel {
public:
    static constexpr float kTabH = 18.0f;
    // Space between the tab buttons and the body box (last row is the body's top border).
    static constexpr float kBodyGap = 4.0f;

    // Floating panel
    static constexpr float kFloatTitleH = 18.0f;
    static constexpr float kFloatMinW = 400.0f;
    static constexpr float kFloatMinH = 170.0f;
    static constexpr float kFloatEdge = 6.0f;   // all four edges and corners resize (see FloatResize.hpp)
    static constexpr float kDragOutPx = 10.0f;  // how far a tab button is dragged before it pops out

    // Where a floating panel is: placed on first use and always kept inside the window.
    [[nodiscard]] static RectPx floatingRect(const BottomPanelState& state, BottomPanelState::Tab tab,
                                             int viewportW, int viewportH) noexcept;

    static constexpr float kFloatBorder = 2.0f;   // the border drawn in renderFloatingFrame
    static constexpr float kFloatPad = 2.0f;      // gap between the border and the body

    // The part under the title bar, kept off the border by kFloatPad.
    [[nodiscard]] static RectPx floatingInnerRect(RectPx frame) noexcept {
        const float inset = kFloatBorder + kFloatPad;
        const float top = kFloatTitleH + kFloatPad;
        return RectPx{
            frame.x + inset,
            frame.y + top,
            std::max(0.0f, frame.w - 2.0f * inset),
            std::max(0.0f, frame.h - top - inset)};
    }

    // A panel in its own OS window is padded the same as the in-app floating panel (border + gap),
    // so the mixer and the roll sit off the window edge the same way.
    [[nodiscard]] static RectPx osWindowInnerRect(int width, int height) noexcept {
        constexpr float kPad = kFloatBorder + kFloatPad;
        return RectPx{kPad, kPad, std::max(0.0f, static_cast<float>(width) - 2.0f * kPad),
                      std::max(0.0f, static_cast<float>(height) - 2.0f * kPad)};
    }

    // What a floating panel shows. The mixer fills the inner area. The piano roll keeps the strip
    // with the SNAP buttons on top, like the docked tab strip, and the notes under it.
    [[nodiscard]] static RectPx floatingBodyRect(RectPx inner, BottomPanelState::Tab tab) noexcept;
    [[nodiscard]] static RectPx floatingStripRect(RectPx inner) noexcept {
        return RectPx{inner.x, inner.y, inner.w, kTabH};
    }
    // An OS window: the strip across its top (SNAP buttons, pin) and the panel's body under it.
    [[nodiscard]] static RectPx osWindowStripRect(int width, int height) noexcept {
        return floatingStripRect(osWindowInnerRect(width, height));
    }
    [[nodiscard]] static RectPx osWindowBodyRect(int width, int height) noexcept {
        return contentRect(osWindowInnerRect(width, height));
    }

    // Title bar drag, edge resize, the DOCK button and (piano roll) the SNAP buttons. Returns true
    // while this floating panel owns the mouse (a press on its title bar or edge, a drag in
    // progress, the DOCK click): the widgets inside it should not see that mouse.
    static bool updateFloating(
        BottomPanelState& state,
        BottomPanelState::Tab tab,
        PianoRollState& roll,
        const MouseInputState& mouse,
        int viewportW,
        int viewportH
    ) noexcept;

    void renderFloatingFrame(
        QuadBatch& batch,
        const BottomPanelState& state,
        BottomPanelState::Tab tab,
        const PianoRollState& roll,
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

    // The SNAP buttons alone, in a strip of their own: the piano roll in an OS window has no tabs.
    // The notes go in contentRect(window bounds), under the strip.
    // `reserved`: width at the right end of the strip taken by other buttons (the pin).
    static void updateSnapStrip(PianoRollState& roll, const MouseInputState& mouse, RectPx strip,
                                float reserved = 0.0f) noexcept;

    // The "keep this window on top" button at the right end of an OS window's strip.
    static constexpr float kOsPinW = 24.0f;
    [[nodiscard]] static RectPx osPinButton(RectPx strip) noexcept;
    [[nodiscard]] static float osPinReserved() noexcept;   // pass as `reserved` to the SNAP strip
    [[nodiscard]] static bool osPinClicked(const MouseInputState& mouse, RectPx strip) noexcept;
    static void renderOsPin(QuadBatch& batch, const IconAtlas& icons, RectPx strip, bool pinned,
                            int viewportW, int viewportH) noexcept;
    void renderSnapStrip(
        QuadBatch& batch,
        const PianoRollState& roll,
        const FontAtlas& font,
        std::vector<GlyphQuadPx>& glyphScratch,
        RectPx strip,
        int viewportW,
        int viewportH,
        ScissorGuard::GlEnableFn glEnableFn,
        ScissorGuard::GlDisableFn glDisableFn,
        ScissorGuard::GlScissorFn glScissorFn,
        float reserved = 0.0f
    ) const noexcept;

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

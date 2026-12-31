#pragma once

#include "ui/AuraTheme.hpp"
#include "ui/Layout2D.hpp"

namespace aura::ui {

    class QuadBatch;

    // Icons are drawn in one flat colour, centred in `slot`. The caller picks the colour so the
    // same icon works on a paper button (ink icon) and on an active button (paper icon).
    struct IconStyle {
        float r{theme::kInk.r};
        float g{theme::kInk.g};
        float b{theme::kInk.b};

        constexpr IconStyle() = default;
        constexpr IconStyle(float r_, float g_, float b_) : r(r_), g(g_), b(b_) {}
        constexpr IconStyle(ColorRgb c) : r(c.r), g(c.g), b(c.b) {}
    };

    enum class ChevronDir { Up, Down, Left, Right };
    enum class PanelEdge { Left, Bottom, Right };

    void drawPlayIcon(QuadBatch& batch, RectPx slot, int viewportW, int viewportH,
                      IconStyle style = {}) noexcept;

    void drawPauseIcon(QuadBatch& batch, RectPx slot, int viewportW, int viewportH,
                       IconStyle style = {}) noexcept;

    void drawStopIcon(QuadBatch& batch, RectPx slot, int viewportW, int viewportH,
                      IconStyle style = {}) noexcept;

    // Line-art metronome. `swing` tilts the pendulum (used for the "on" state).
    void drawMetronomeIcon(QuadBatch& batch, RectPx slot, int viewportW, int viewportH,
                           bool swing, IconStyle style = {}) noexcept;

    // Automation: a small zig-zag curve with a square node on each corner.
    void drawAutomationIcon(QuadBatch& batch, RectPx slot, int viewportW, int viewportH,
                            IconStyle style = {}) noexcept;

    // A few piano keys: an outline with white-key dividers and black keys.
    void drawPianoIcon(QuadBatch& batch, RectPx slot, int viewportW, int viewportH,
                       IconStyle style = {}) noexcept;

    // Open "V"-shaped arrow. Down = the panel will tuck away downward, Up = it will come back.
    void drawChevronIcon(QuadBatch& batch, RectPx slot, int viewportW, int viewportH,
                         ChevronDir dir, IconStyle style = {}) noexcept;

    // A circle with its right half filled ("light / dark"), for the theme button.
    void drawThemeIcon(QuadBatch& batch, RectPx slot, int viewportW, int viewportH,
                       IconStyle style = {}) noexcept;

    // Curved arrow, 11 x 9 px: undo points left, redo is its mirror image.
    void drawUndoIcon(QuadBatch& batch, RectPx slot, int viewportW, int viewportH,
                      IconStyle style = {}) noexcept;
    void drawRedoIcon(QuadBatch& batch, RectPx slot, int viewportW, int viewportH,
                      IconStyle style = {}) noexcept;

    // Three little sliders, for the settings button.
    void drawSettingsIcon(QuadBatch& batch, RectPx slot, int viewportW, int viewportH,
                          IconStyle style = {}) noexcept;

    // Tiny window-layout glyph for the view toggles: a frame with one edge strip.
    // `open` fills the strip (panel shown); closed leaves it hollow (panel folded away).
    void drawPanelToggleIcon(QuadBatch& batch, RectPx slot, int viewportW, int viewportH,
                             PanelEdge edge, bool open, IconStyle style = {}) noexcept;

} // namespace aura::ui

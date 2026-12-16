#pragma once

#include "ui/Layout2D.hpp"
#include "ui/FontAtlas.hpp"
#include "ui/TextDraw.hpp"
#include "ui/PianoRollState.hpp"

#include <vector>

class MidiPattern;

namespace aura::ui {

class QuadBatch;

// Note editor: pitch rows on the left keyboard, time to the right, velocity lane at the bottom.
//
//   +------+----------------------------+-+
//   |      | ruler (bars / beats)       | |
//   +------+----------------------------+-+
//   | keys | note grid                  |^| <- vertical scrollbar
//   +------+----------------------------+-+
//   | VEL  | velocity bars              | |
//   +------+----------------------------+-+
//   |      | horizontal scrollbar       | |
//   +------+----------------------------+-+
//
// Left click empty grid: new note (drag to set its length). Left click a note: select and move it,
// drag its right edge to resize. Right click or Delete: remove. Wheel: scroll. Ctrl+wheel: zoom.
// Ctrl+click: add to selection. Ctrl+drag on empty grid: box select. Ctrl+A/C/X/V: all, copy, cut, paste.
// Edits the pattern directly, so this is UI thread only.
class PianoRollWidget {
public:
    static constexpr float kRulerH = 18.0f;
    static constexpr float kKeysW = 44.0f;
    static constexpr float kRowH = 14.0f;
    static constexpr float kScrollbarSize = 13.0f;
    static constexpr int kMaxBeats = 128;
    static constexpr float kMinPxPerBeat = 12.0f;
    static constexpr float kMaxPxPerBeat = 240.0f;

    static void update(
        PianoRollState& state,
        const MouseInputState& mouse,
        float dtSec,
        RectPx bounds,
        MidiPattern& pattern
    ) noexcept;

    // Scrolls to a clip that was just opened: sideways to where the clip starts in the pattern
    // (offsetBeats), and up/down to centre the notes the clip plays. Zoom is left alone. Jumps at
    // once, no glide. With no notes it keeps the usual starting row (around C5).
    static void focusOnClip(
        PianoRollState& state,
        RectPx bounds,
        const MidiPattern& pattern,
        const MidiClipInstance& clip
    ) noexcept;

    // Shown when no clip is open: a blank panel with a short hint.
    void renderEmpty(
        QuadBatch& batch,
        const FontAtlas& font,
        std::vector<GlyphQuadPx>& glyphScratch,
        RectPx bounds,
        int viewportW,
        int viewportH,
        ScissorGuard::GlEnableFn glEnableFn,
        ScissorGuard::GlDisableFn glDisableFn,
        ScissorGuard::GlScissorFn glScissorFn
    ) const noexcept;

    // playheadBeats is relative to the start of the pattern. [clipStartBeat, clipEndBeat) is the part
    // of the pattern the open clip plays: the rest is shaded, and notes wholly outside it are dimmed
    // because they are silent.
    void render(
        QuadBatch& batch,
        const PianoRollState& state,
        const MidiPattern& pattern,
        double playheadBeats,
        double clipStartBeat,
        double clipEndBeat,
        int beatsPerBar,
        const FontAtlas& font,
        std::vector<GlyphQuadPx>& glyphScratch,
        RectPx bounds,
        int viewportW,
        int viewportH,
        ScissorGuard::GlEnableFn glEnableFn,
        ScissorGuard::GlDisableFn glDisableFn,
        ScissorGuard::GlScissorFn glScissorFn
    ) const noexcept;
};

} // namespace aura::ui

#pragma once

#include "ui/FontAtlas.hpp"
#include "ui/Layout2D.hpp"
#include "ui/UiSnapshot.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

class Mixer;
class Transport;

namespace aura::ui {

class QuadBatch;

// Things the timeline remembers between frames. main.cpp owns one of these.
struct TimelineState {
    enum class Drag : std::uint8_t { None, Ruler, VScroll, HScroll };

    float scrollX{0.0f};      // pixels scrolled to the right
    float scrollY{0.0f};      // pixels scrolled down
    Drag drag{Drag::None};    // what the mouse is currently dragging
    float grabOffset{0.0f};   // where on the scrollbar handle the mouse grabbed it
};

class TimelineWidget {
public:
    // Sizes in pixels. Same numbers as AuraUi.
    static constexpr float kTitleH = 22.0f;
    static constexpr float kRulerH = 24.0f;
    static constexpr float kLaneH = 54.0f;       // height of one track
    static constexpr float kHeadW = 156.0f;      // width of the track names column
    static constexpr float kBeatPx = 20.0f;      // width of one beat
    static constexpr int kBeats = 128;           // length of the timeline
    static constexpr float kScrollbarSize = 13.0f;
    static constexpr float kWheelStepX = 60.0f;
    static constexpr float kWheelStepY = 54.0f;

    // Mouse input: ruler scrubbing, scrollbars, mouse wheel. Call once per frame before render().
    static void update(
        TimelineState& state,
        const MouseInputState& mouse,
        RectPx bounds,
        Transport& transport,
        unsigned int sampleRate,
        std::size_t trackCount
    ) noexcept;

    void render(
        QuadBatch& batch,
        const UiSnapshot& snapshot,
        const TimelineState& state,
        const Mixer* mixer,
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

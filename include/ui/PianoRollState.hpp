#pragma once

#include <cstdint>

namespace aura::ui {

// Everything the piano roll remembers between frames. UiMain owns one of these.
struct PianoRollState {
    enum class Drag : std::uint8_t { None, Move, Resize, Velocity, HScroll, VScroll };

    static constexpr int kNoNote = -1;

    // Snap choices, index into kSnapBeats. 0 = 1/4 note, 1 = 1/8, 2 = 1/16.
    static constexpr double kSnapBeats[3] = {1.0, 0.5, 0.25};

    float scrollX{0.0f};      // pixels, 0 = beat 0 at the left edge
    float scrollY{770.0f};    // pixels from the top (pitch 127). 770 = (127-72)*14, so C5 is near the top
    float targetScrollX{0.0f};      // must match scrollX
    float targetScrollY{770.0f};    // must match scrollY
    float pxPerBeat{48.0f};   // zoom
    std::uint8_t snapIndex{1};

    int selected{kNoNote};

    Drag drag{Drag::None};
    int dragNote{kNoNote};
    double grabOffsetBeats{0.0};   // Move: mouse beat minus note start at the moment of the click
    float grabOffsetPx{0.0f};      // scrollbar: where on the thumb we grabbed it

    std::uint8_t lastVelocity{100};  // new notes use this

    [[nodiscard]] double snapStep() const noexcept { return kSnapBeats[snapIndex < 3 ? snapIndex : 1]; }
};

} // namespace aura::ui

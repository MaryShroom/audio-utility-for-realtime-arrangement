#pragma once

#include "MidiClip.hpp"

#include <cstdint>
#include <vector>

namespace aura::ui {

// Everything the piano roll remembers between frames. UiMain owns one of these.
struct PianoRollState {
    enum class Drag : std::uint8_t { None, Move, Resize, Velocity, HScroll, VScroll, Box };

    static constexpr int kNoNote = -1;

    // Snap choices, index into kSnapBeats. 0 = 1/4 note, 1 = 1/8, 2 = 1/16.
    static constexpr double kSnapBeats[3] = {1.0, 0.5, 0.25};

    float scrollX{0.0f};      // pixels, 0 = beat 0 at the left edge
    float scrollY{770.0f};    // pixels from the top (pitch 127). 770 = (127-72)*14, so C5 is near the top
    float targetScrollX{0.0f};      // must match scrollX
    float targetScrollY{770.0f};    // must match scrollY
    float pxPerBeat{48.0f};   // zoom
    std::uint8_t snapIndex{1};

    Drag drag{Drag::None};
    int dragNote{kNoNote};
    double grabOffsetBeats{0.0};   // Move: mouse beat minus note start at the moment of the click
    float grabOffsetPx{0.0f};      // scrollbar: where on the thumb we grabbed it

    std::uint8_t lastVelocity{100};  // new notes use this

    std::vector<MidiNote> dragOrigin;  // the notes as they were when the drag started
    std::vector<MidiNote> clipboard;   // copied notes, startBeat counted from the earliest one
    double clipboardEndBeat{0.0};      // where the copied notes ended, used when pasting off-grid

    // Box selection corners, in content pixels (independent of scrolling).
    float boxX0{0.0f};
    float boxY0{0.0f};
    float boxX1{0.0f};
    float boxY1{0.0f};

    // A right-click on empty grid asks for the roll menu; UiMain takes the request (position in the
    // pixels of the window that holds the roll).
    bool menuRequest{false};
    float menuX{0.0f};
    float menuY{0.0f};

    [[nodiscard]] double snapStep() const noexcept { return kSnapBeats[snapIndex < 3 ? snapIndex : 1]; }
};

} // namespace aura::ui

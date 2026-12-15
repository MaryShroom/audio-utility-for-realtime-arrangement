#pragma once

#include "AudioClip.hpp"

#include <cstdint>
#include <vector>

namespace aura::ui {

    // Things the timeline remembers between frames. main.cpp owns one of these.
    struct TimelineState {
        enum class Drag : std::uint8_t { None, Ruler, VScroll, HScroll, ClipMove, ClipTrimStart, ClipTrimEnd };

        float scrollX{0.0f};      // pixels scrolled to the right
        float scrollY{0.0f};      // pixels scrolled down
        float targetScrollX{0.0f};// where scrollX is gliding to
        float targetScrollY{0.0f};// where scrollY is gliding to
        Drag drag{Drag::None};    // what the mouse is currently dragging
        float grabOffset{0.0f};   // where on the scrollbar handle the mouse grabbed it

        // Selected clip (-1 = none). The index is into the track's clip list.
        int selTrack{-1};
        int selClip{-1};

        // While a clip is dragged: the track's list before the drag (for undo), where inside
        // the clip the mouse grabbed it (in frames), and whether anything moved yet.
        std::vector<AudioClip> dragBefore;
        double grabFrames{0.0};
        bool dragChanged{false};
    };

} // namespace aura::ui

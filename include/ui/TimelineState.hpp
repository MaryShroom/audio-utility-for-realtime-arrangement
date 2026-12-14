#pragma once

#include <cstdint>

namespace aura::ui {

    // Things the timeline remembers between frames. main.cpp owns one of these.
    struct TimelineState {
        enum class Drag : std::uint8_t { None, Ruler, VScroll, HScroll };

        float scrollX{0.0f};      // pixels scrolled to the right
        float scrollY{0.0f};      // pixels scrolled down
        float targetScrollX{0.0f};// where scrollX is gliding to
        float targetScrollY{0.0f};// where scrollY is gliding to
        Drag drag{Drag::None};    // what the mouse is currently dragging
        float grabOffset{0.0f};   // where on the scrollbar handle the mouse grabbed it
    };

} // namespace aura::ui

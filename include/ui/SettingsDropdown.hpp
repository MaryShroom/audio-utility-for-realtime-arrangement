#pragma once

#include "ui/AppSettings.hpp"
#include "ui/Layout2D.hpp"
#include "ui/FontAtlas.hpp"
#include "ui/TextDraw.hpp"

#include <array>
#include <vector>

namespace aura::ui {

class QuadBatch;

struct SettingsDropdownState {
    bool open{false};
};

// The small box under the transport bar's settings button.
class SettingsDropdown {
public:
    static constexpr std::array<int, 4> kFpsChoices{30, 60, 120, 144};
    static constexpr std::array<int, 4> kIdleChoices{16, 33, 66, 100};

    // Rectangles shared by update() and render(), so clicks always match the drawing.
    struct Geometry {
        RectPx panel{};
        RectPx fpsLabel{};
        std::array<RectPx, 4> fps{};
        RectPx idleLabel{};
        std::array<RectPx, 4> idle{};
        RectPx themeLabel{};
        std::array<RectPx, 3> theme{};   // Paper / Dark / Blueprint
        RectPx menuButton{};   // "Menus: in window / own window"
        RectPx clickButton{};  // "Click: follows sound / on playhead"
        RectPx recordButton{}; // "Record input: both / left / right"
        RectPx monitorButton{}; // "Monitor input: off / on"
        RectPx countInButton{}; // "Count-in: off / 1 bar / 2 bars"
        RectPx midiLabel{};     // "MIDI controllers" (and the line "none found" under it)
        static constexpr std::size_t kMaxMidiRows = 6;
        std::array<RectPx, kMaxMidiRows> midi{};   // one toggle per controller found
        std::size_t midiRows{0};
        RectPx note{};
    };
    [[nodiscard]] static Geometry computeGeometry(RectPx button, int viewportW, std::size_t midiFound = 0) noexcept;

    // Opens/closes the box and applies clicks. Returns true when a setting changed.
    static bool update(SettingsDropdownState& state, const MouseInputState& mouse,
                       RectPx button, int viewportW, AppSettings& settings) noexcept;

    // Call last in the frame so the box sits on top. Needs batch.begin() beforehand.
    static void render(QuadBatch& batch, const AppSettings& settings, const MouseInputState& mouse,
                       const FontAtlas& font, const FontAtlas& smallFont,
                       std::vector<GlyphQuadPx>& scratch,
                       RectPx button, int viewportW, int viewportH) noexcept;
};

} // namespace aura::ui

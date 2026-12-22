#pragma once

#include "ui/UiSnapshot.hpp"
#include "ui/Layout2D.hpp"

namespace aura::ui {

class QuadBatch;

struct TransportButtonRects {
    RectPx play{};
    RectPx pause{};
    RectPx stop{};
    RectPx metronome{};

    // Opens the settings dropdown; sits just left of the view toggles.
    RectPx settings{};

    // Next theme; just left of the settings button. Empty when the bar has no room for it.
    RectPx theme{};

    // View toggles at the right end of the bar: left panel, bottom panel, right panel.
    // Empty when the bar is too narrow for them.
    RectPx viewLeft{};
    RectPx viewBottom{};
    RectPx viewRight{};
};

// Which panels are currently shown (after auto-folding), for the view toggle icons.
struct PanelVisibility {
    bool left{true};
    bool bottom{true};
    bool right{true};
};

class TransportIndicator {
public:
    [[nodiscard]] static TransportButtonRects computeButtonRects(
        RectPx bounds,
        int viewportW,
        int viewportH
    ) noexcept;

    void render(
        QuadBatch& batch,
        const UiSnapshot& snapshot,
        bool metronomeEnabled,
        RectPx bounds,
        int viewportW,
        int viewportH,
        const MouseInputState& mouse = {},
        PanelVisibility views = {},
        bool settingsOpen = false
    ) const noexcept;
};

} // namespace aura::ui

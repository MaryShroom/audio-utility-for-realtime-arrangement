#pragma once

#include "ui/UiSnapshot.hpp"
#include "ui/Layout2D.hpp"

namespace aura::ui {

class QuadBatch;

struct TransportButtonRects {
    RectPx play{};
    RectPx pause{};
    RectPx stop{};
    // RECORD: starts an audio take on the armed track (a red dot, lit while recording). Right after Stop.
    RectPx record{};
    RectPx metronome{};
    // PIANO: the computer keyboard plays the selected MIDI track. After the metronome.
    RectPx pianoKeys{};
    // AUTO: record knobs that no lane drives into new lanes (a red dot). Next to the metronome, so it stays
    // as long as the transport buttons do.
    RectPx autoRec{};

    // Opens the settings dropdown; sits just left of the view toggles.
    RectPx settings{};

    // Next theme; just left of the settings button. Empty when the bar has no room for it.
    RectPx theme{};

    // Undo, redo and Render..., in a group just left of the theme button (or of the settings button
    // when there is no theme button). Each is empty when the bar has no room; undo and redo go last.
    RectPx undo{};
    RectPx redo{};
    RectPx render{};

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

// What the buttons need to know besides the mouse.
struct TransportExtras {
    bool canUndo{false};
    bool canRedo{false};
    float renderProgress{-1.0f};   // 0..1 while a render runs, < 0 when none
    bool autoRecord{false};        // the AUTO button is on
    bool recording{false};         // an audio take is being recorded
    bool pianoKeys{false};         // the computer keyboard is a piano
    char pianoLabel[8]{};          // while it is: the lowest key's note ("C3"), shown on the button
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
        bool settingsOpen = false,
        TransportExtras extras = {}
    ) const noexcept;
};

} // namespace aura::ui

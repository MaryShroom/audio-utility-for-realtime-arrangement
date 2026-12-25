#pragma once

#include "ui/Layout2D.hpp"
#include "ui/UiSnapshot.hpp"
#include "ui/FontAtlas.hpp"
#include "ui/TextDraw.hpp"

#include <string>
#include <vector>
#include <cstddef>

class Mixer;
class AudioEngine;

namespace aura::ui {

class QuadBatch;

struct MixerState {
    enum class Drag {
        None,
        TrackFader,
        TrackPan,
        MasterFader,
        HorizontalScrollbar
    };

    Drag drag{Drag::None};
    std::size_t activeTrack{0};
    float dragStartX{0.0f};
    float dragStartY{0.0f};
    float dragStartVal{0.0f};
    float scrollPx{0.0f};
    float targetScrollPx{0.0f};
    float scrollGrabOffset{0.0f};
    bool prevLeftDown{false};
    // A right-click on a strip: the owner opens the track menu there and sets menuTrack back to -1.
    // menuX / menuY are in this widget's window (pixels).
    int menuTrack{-1};
    float menuX{0.0f};
    float menuY{0.0f};
    // Renaming in the strip. The owner sets renameTrack (the strip being edited, or -1); update() asks
    // for a rename with renameRequest (double-click on a name) and for the edit to end with
    // renameCommit (a click anywhere but on that name). The owner sets both back.
    int renameTrack{-1};
    int renameRequest{-1};
    bool renameCommit{false};
    // The mouse on the name box being edited (one frame, set by update(), cleared by the owner after
    // it has used them). renameBoxW > 0 means the box is visible in this widget.
    float renameBoxW{0.0f};
    float renameMouseX{0.0f};    // mouse x, from the box's left edge
    bool renamePress{false};     // left button went down inside the box
    bool renameDouble{false};    // ... as a double-click
    bool renameHeld{false};      // left button is down

    // One finished edit of a strip: the end of a fader or pan drag, or a click on M / S. The owner
    // makes it one undo step (the value is already on the track) and sets `ready` back to false.
    // `strip` counts the tracks first, then the return buses. Only a drag that changed the value counts.
    struct Edit {
        enum Kind { Gain = 0, Pan = 1, Mute = 2, Solo = 3 };
        bool ready{false};
        int kind{Gain};
        std::size_t strip{0};
        float from{0.0f};
        float to{0.0f};
    };
    Edit edit;
    float dragFrom{0.0f};   // the fader / pan value when the drag began
};

// A track name being edited in its strip (the text and cursor live in TimelineState; UiMain builds this).
struct MixerRenameView {
    int track{-1};                      // -1: nothing is being renamed in the mixer
    const std::string* text{nullptr};
    std::size_t cursor{0};
    std::size_t anchor{0};
};

class MixerWidget {
public:
    void render(
        QuadBatch& batch,
        const UiSnapshot& snapshot,
        const FontAtlas& font,
        std::vector<GlyphQuadPx>& glyphScratch,
        RectPx bounds,
        int viewportW,
        int viewportH,
        ScissorGuard::GlEnableFn glEnableFn,
        ScissorGuard::GlDisableFn glDisableFn,
        ScissorGuard::GlScissorFn glScissorFn,
        float scrollPx = 0.0f,
        bool scrollGrabbed = false,
        const MixerRenameView* rename = nullptr
    ) const noexcept;

    // The name box of a strip header (the strip's left edge and the widget's top), and the byte
    // position in `text` closest to a mouse x inside it. The box scrolls the text so the cursor stays
    // in view; `cursor` is where it scrolled to.
    [[nodiscard]] static RectPx renameBox(float stripX, float top) noexcept;
    [[nodiscard]] static float renameShift(const FontAtlas& font, const std::string& text,
                                           std::size_t cursor, float boxW) noexcept;
    [[nodiscard]] static std::size_t renameByteAt(const FontAtlas& font, const std::string& text,
                                                  std::size_t cursor, float boxW, float mouseX) noexcept;

    static void update(
        MixerState& state,
        const MouseInputState& mouse,
        float dtSec,
        RectPx bounds,
        Mixer& mixer,
        AudioEngine& engine
    ) noexcept;
};

} // namespace aura::ui

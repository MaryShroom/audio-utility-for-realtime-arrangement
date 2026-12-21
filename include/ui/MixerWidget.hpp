#pragma once

#include "ui/Layout2D.hpp"
#include "ui/UiSnapshot.hpp"
#include "ui/FontAtlas.hpp"
#include "ui/TextDraw.hpp"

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
        bool scrollGrabbed = false
    ) const noexcept;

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

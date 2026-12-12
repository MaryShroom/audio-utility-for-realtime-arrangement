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
        MasterFader
    };

    Drag drag{Drag::None};
    std::size_t activeTrack{0};
    float dragStartY{0.0f};
    float dragStartVal{0.0f};
    bool prevLeftDown{false};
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
        ScissorGuard::GlScissorFn glScissorFn
    ) const noexcept;

    static void update(
        MixerState& state,
        const MouseInputState& mouse,
        RectPx bounds,
        Mixer& mixer,
        AudioEngine& engine
    ) noexcept;
};

} // namespace aura::ui

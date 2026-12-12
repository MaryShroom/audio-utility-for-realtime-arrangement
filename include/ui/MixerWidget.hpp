#pragma once

#include "ui/Layout2D.hpp"
#include "ui/UiSnapshot.hpp"
#include "ui/FontAtlas.hpp"
#include "ui/TextDraw.hpp"

#include <vector>

namespace aura::ui {

class QuadBatch;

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
};

} // namespace aura::ui

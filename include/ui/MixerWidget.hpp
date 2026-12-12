#pragma once

#include "ui/Layout2D.hpp"
#include "ui/UiSnapshot.hpp"

namespace aura::ui {

class QuadBatch;

class MixerWidget {
public:
    void render(
        QuadBatch& batch,
        const UiSnapshot& snapshot,
        RectPx bounds,
        int viewportW,
        int viewportH,
        ScissorGuard::GlEnableFn glEnableFn,
        ScissorGuard::GlDisableFn glDisableFn,
        ScissorGuard::GlScissorFn glScissorFn
    ) const noexcept;
};

} // namespace aura::ui

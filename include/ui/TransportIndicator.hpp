#pragma once

#include "ui/UiSnapshot.hpp"
#include "ui/Layout2D.hpp"

namespace aura::ui {

class QuadBatch;

class TransportIndicator {
public:
    void render(
        QuadBatch& batch,
        const UiSnapshot& snapshot,
        RectPx bounds,
        int viewportW,
        int viewportH
    ) const noexcept;
};

} // namespace aura::ui

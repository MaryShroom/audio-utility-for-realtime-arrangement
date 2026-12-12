#pragma once

#include "ui/UiSnapshot.hpp"
#include "ui/Layout2D.hpp"

namespace aura::ui {

class QuadBatch;

struct TransportButtonRects {
    RectPx play{};
    RectPx pause{};
    RectPx stop{};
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
        RectPx bounds,
        int viewportW,
        int viewportH
    ) const noexcept;
};

} // namespace aura::ui

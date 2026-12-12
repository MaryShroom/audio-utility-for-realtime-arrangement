#pragma once

#include "ui/Layout2D.hpp"

namespace aura::ui {

    class QuadBatch;

    struct IconStyle {
        float r{0.12f};
        float g{0.14f};
        float b{0.16f};
    };

    void drawPlayIcon(
        QuadBatch& batch,
        RectPx slot,
        int viewportW,
        int viewportH,
        IconStyle style = {}
    ) noexcept;

    void drawPauseIcon(
        QuadBatch& batch,
        RectPx slot,
        int viewportW,
        int viewportH,
        IconStyle style = {}
    ) noexcept;

    void drawStopIcon(
        QuadBatch& batch,
        RectPx slot,
        int viewportW,
        int viewportH,
        IconStyle style = {}
    ) noexcept;

} // namespace aura::ui

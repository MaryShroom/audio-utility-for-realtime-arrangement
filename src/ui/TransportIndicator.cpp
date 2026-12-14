#include "ui/TransportIndicator.hpp"
#include "ui/QuadBatch.hpp"
#include "ui/Layout2D.hpp"
#include "ui/Icons.hpp"
#include "ui/AuraTheme.hpp"

#include <algorithm>
#include <cmath>

namespace aura::ui {

namespace {

void drawMetronomeIcon(
    QuadBatch& batch,
    RectPx slot,
    bool active,
    int viewportW,
    int viewportH
) noexcept {
    if (slot.w <= 4.0f || slot.h <= 4.0f) return;

    const float padX = std::max(4.0f, slot.w * 0.22f);
    const float padY = std::max(5.0f, slot.h * 0.22f);
    const RectPx clip{
        slot.x + padX,
        slot.y + padY,
        std::max(1.0f, slot.w - 2.0f * padX),
        std::max(1.0f, slot.h - 2.0f * padY)
    };

    const float cx = clip.x + clip.w * 0.5f;
    const float bottomY = clip.y + clip.h;
    const float topY = clip.y;

    // Tapered metronome body (trapezoid clipped to slot inner box)
    const float halfBase = std::max(4.0f, clip.w * 0.44f);
    const float halfTop = std::max(2.0f, clip.w * 0.22f);
    emitClippedTrianglePx(
        batch,
        cx - halfTop, topY,
        cx + halfTop, topY,
        cx + halfBase, bottomY,
        clip,
        viewportW, viewportH,
        theme::kInk.r, theme::kInk.g, theme::kInk.b
    );
    emitClippedTrianglePx(
        batch,
        cx - halfTop, topY,
        cx + halfBase, bottomY,
        cx - halfBase, bottomY,
        clip,
        viewportW, viewportH,
        theme::kInk.r, theme::kInk.g, theme::kInk.b
    );

    // Pendulum arm & bob in contrast color so it reads clearly against the body
    const float armAngle = active ? -0.42f : 0.0f;
    const float pivotX = cx;
    const float pivotY = bottomY - 2.0f;
    const float armLen = std::max(5.0f, clip.h * 0.85f);
    const float tipX = pivotX + std::sin(armAngle) * armLen;
    const float tipY = pivotY - std::cos(armAngle) * armLen;

    const float fgR = active ? theme::kPaper.r : theme::kPaper.r;
    const float fgG = active ? theme::kPaper.g : theme::kPaper.g;
    const float fgB = active ? theme::kPaper.b : theme::kPaper.b;

    emitClippedLinePx(
        batch,
        pivotX, pivotY,
        tipX, tipY,
        1.5f,
        clip,
        viewportW, viewportH,
        fgR, fgG, fgB
    );
    addCirclePx(
        batch,
        tipX, tipY,
        1.8f,
        viewportW, viewportH,
        fgR, fgG, fgB
    );
}

} // namespace

TransportButtonRects TransportIndicator::computeButtonRects(
    RectPx bounds,
    int viewportW,
    int viewportH
) noexcept {
    TransportButtonRects out{};
    if (viewportW <= 0 || viewportH <= 0 || bounds.w <= 0.0f || bounds.h <= 0.0f) {
        return out;
    }

    const float pad = std::min(6.0f, bounds.h * 0.15f);
    const float innerX = bounds.x + pad;
    const float innerY = bounds.y + pad;
    const float innerW = std::max(0.0f, bounds.w - 2.0f * pad);
    const float innerH = std::max(0.0f, bounds.h - 2.0f * pad);
    if (innerW <= 0.0f || innerH <= 0.0f) {
        return out;
    }

    const float btnW = std::clamp(innerH, 20.0f, 32.0f);
    const float btnGap = 5.0f;
    float cursorX = innerX + 4.0f;
    const float rightLimit = innerX + innerW;

    auto takeSlot = [&](float& x) noexcept -> RectPx {
        if (x + btnW > rightLimit) return RectPx{};
        const RectPx r{x, innerY, btnW, innerH};
        x += btnW + btnGap;
        return r;
    };

    out.play = takeSlot(cursorX);
    out.pause = takeSlot(cursorX);
    out.stop = takeSlot(cursorX);
    out.metronome = takeSlot(cursorX);
    return out;
}

void TransportIndicator::render(
    QuadBatch& batch,
    const UiSnapshot& snapshot,
    bool metronomeEnabled,
    RectPx bounds,
    int viewportW,
    int viewportH
) const noexcept {
    if (viewportW <= 0 || viewportH <= 0 || bounds.w <= 0.0f || bounds.h <= 0.0f) return;

    const TransportButtonRects buttons = computeButtonRects(bounds, viewportW, viewportH);
    const float pad = std::min(6.0f, bounds.h * 0.15f);
    const float innerW = std::max(0.0f, bounds.w - 2.0f * pad);
    const float innerH = std::max(0.0f, bounds.h - 2.0f * pad);
    if (innerW <= 0.0f || innerH <= 0.0f) return;

    // AuraUi-inspired light-paper top bar background and slot tones
    addRectPx(batch, bounds, viewportW, viewportH, 0.97f, 0.97f, 0.96f);

    // Play / Pause / Stop indicator blocks (matching drawTopBar order)
    auto drawSlot = [&](RectPx rect, bool active, float ar, float ag, float ab) noexcept {
        if (rect.w <= 0.0f || rect.h <= 0.0f) return;
        if (active) {
            addRectPx(batch, rect, viewportW, viewportH, ar, ag, ab);
        } else {
            addRectPx(batch, rect, viewportW, viewportH, 0.84f, 0.84f, 0.83f);
        }

        emitRectOutlinePx(
            batch,
            rect,
            viewportW,
            viewportH,
            1.0f,
            theme::kInk.r,
            theme::kInk.g,
            theme::kInk.b
        );
    };

    drawSlot(buttons.play, snapshot.playing, 0.25f, 0.68f, 0.42f);
    drawPlayIcon(batch, buttons.play, viewportW, viewportH);
    drawSlot(buttons.pause, snapshot.paused, 0.82f, 0.68f, 0.24f);
    drawPauseIcon(batch, buttons.pause, viewportW, viewportH);

    const bool stopped = !snapshot.playing && !snapshot.paused;
    drawSlot(buttons.stop, stopped, 0.62f, 0.62f, 0.60f);
    drawStopIcon(batch, buttons.stop, viewportW, viewportH);

    drawSlot(buttons.metronome, metronomeEnabled, 0.28f, 0.56f, 0.84f);
    drawMetronomeIcon(batch, buttons.metronome, metronomeEnabled, viewportW, viewportH);
}

} // namespace aura::ui

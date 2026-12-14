#include "ui/TransportIndicator.hpp"
#include "ui/QuadBatch.hpp"
#include "ui/Layout2D.hpp"
#include "ui/Icons.hpp"
#include "ui/AuraTheme.hpp"

#include <algorithm>
#include <cmath>

namespace aura::ui {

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

    // AuraUi-inspired light-paper top bar background
    addRectPx(batch, bounds, viewportW, viewportH, 0.97f, 0.97f, 0.96f);

    // Paper button with an ink outline. "Active" inverts it (ink fill, paper icon), the same
    // language as the SNAP buttons. Returns the colour the icon should use.
    auto drawButton = [&](RectPx rect, ColorRgb fill, ColorRgb icon) noexcept -> IconStyle {
        if (rect.w > 0.0f && rect.h > 0.0f) {
            addRectPx(batch, rect, viewportW, viewportH, fill.r, fill.g, fill.b);
            emitRectOutlinePx(batch, rect, viewportW, viewportH, 1.0f,
                              theme::kInk.r, theme::kInk.g, theme::kInk.b);
        }
        return IconStyle{icon};
    };
    auto buttonFor = [&](RectPx rect, bool active) noexcept -> IconStyle {
        return active ? drawButton(rect, theme::kInk, theme::kPaper)
                      : drawButton(rect, theme::kPaper, theme::kInk);
    };

    drawPlayIcon(batch, buttons.play, viewportW, viewportH, buttonFor(buttons.play, snapshot.playing));
    drawPauseIcon(batch, buttons.pause, viewportW, viewportH, buttonFor(buttons.pause, snapshot.paused));

    // Stop is "lit" while idle. A solid black square at rest would be too heavy, so it sinks
    // into a soft grey instead.
    const bool stopped = !snapshot.playing && !snapshot.paused;
    drawStopIcon(batch, buttons.stop, viewportW, viewportH,
                 stopped ? drawButton(buttons.stop, theme::kGrid, theme::kInk)
                         : drawButton(buttons.stop, theme::kPaper, theme::kInk));

    drawMetronomeIcon(batch, buttons.metronome, viewportW, viewportH, metronomeEnabled,
                      buttonFor(buttons.metronome, metronomeEnabled));
}

} // namespace aura::ui

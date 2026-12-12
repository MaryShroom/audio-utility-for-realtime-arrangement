#include "ui/TransportIndicator.hpp"
#include "ui/QuadBatch.hpp"
#include "ui/Layout2D.hpp"
#include "ui/Icons.hpp"

#include <algorithm>
#include <cmath>

namespace aura::ui {

namespace {

float sanitizePeak(float v) noexcept {
    if (!std::isfinite(v) || v <= 0.0f) return 0.0f;
    return std::min(v, 1.5f);
}

void setMeterColor(float peak, float& r, float& g, float& b) noexcept {
    if (peak >= 0.90f) {
        r = 0.78f; g = 0.22f; b = 0.20f; // Crisp red near 0 dBFS / clip
    } else if (peak >= 0.70f) {
        r = 0.84f; g = 0.62f; b = 0.14f; // Rich amber/yellow in hot zone
    } else {
        r = 0.24f; g = 0.58f; b = 0.38f; // Clear green in nominal zone
    }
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
    return out;
}

void TransportIndicator::render(
    QuadBatch& batch,
    const UiSnapshot& snapshot,
    RectPx bounds,
    int viewportW,
    int viewportH
) const noexcept {
    if (viewportW <= 0 || viewportH <= 0 || bounds.w <= 0.0f || bounds.h <= 0.0f) return;

    const TransportButtonRects buttons = computeButtonRects(bounds, viewportW, viewportH);
    const float pad = std::min(6.0f, bounds.h * 0.15f);
    const float innerX = bounds.x + pad;
    const float innerY = bounds.y + pad;
    const float innerW = std::max(0.0f, bounds.w - 2.0f * pad);
    const float innerH = std::max(0.0f, bounds.h - 2.0f * pad);
    if (innerW <= 0.0f || innerH <= 0.0f) return;

    // AuraUi-inspired light-paper top bar background and slot tones
    addRectPx(batch, bounds, viewportW, viewportH, 0.97f, 0.97f, 0.96f);
    addRectPx(batch, RectPx{innerX, innerY, innerW, innerH}, viewportW, viewportH, 0.93f, 0.93f, 0.92f);

    float cursorX = innerX + 4.0f;
    if (buttons.stop.w > 0.0f) {
        cursorX = buttons.stop.x + buttons.stop.w + 8.0f;
    } else if (buttons.pause.w > 0.0f) {
        cursorX = buttons.pause.x + buttons.pause.w + 8.0f;
    } else if (buttons.play.w > 0.0f) {
        cursorX = buttons.play.x + buttons.play.w + 8.0f;
    }
    const float rightLimit = innerX + innerW;

    // Play / Pause / Stop indicator blocks (matching drawTopBar order)
    auto drawSlot = [&](RectPx rect, bool active, float ar, float ag, float ab) noexcept {
        if (rect.w <= 0.0f || rect.h <= 0.0f) return;
        if (active) {
            addRectPx(batch, rect, viewportW, viewportH, ar, ag, ab);
        } else {
            addRectPx(batch, rect, viewportW, viewportH, 0.84f, 0.84f, 0.83f);
        }
    };

    drawSlot(buttons.play, snapshot.playing, 0.25f, 0.68f, 0.42f);
    drawPlayIcon(batch, buttons.play, viewportW, viewportH);
    drawSlot(buttons.pause, snapshot.paused, 0.82f, 0.68f, 0.24f);
    drawPauseIcon(batch, buttons.pause, viewportW, viewportH);

    const bool stopped = !snapshot.playing && !snapshot.paused;
    drawSlot(buttons.stop, stopped, 0.62f, 0.62f, 0.60f);
    drawStopIcon(batch, buttons.stop, viewportW, viewportH);

    // Right-aligned Master Peak Meter (L top, R bottom)
    const float meterAreaW = std::clamp(innerW * 0.22f, 72.0f, 220.0f);
    const float meterX = std::max(cursorX + 8.0f, rightLimit - meterAreaW);
    const float actualMeterW = std::max(0.0f, rightLimit - meterX);

    // Center beat/time readout strip between transport buttons and meter
    const float midX = cursorX;
    const float midW = std::max(0.0f, meterX - 8.0f - midX);

    if (midW > 12.0f) {
        addRectPx(batch, RectPx{midX, innerY, midW, innerH}, viewportW, viewportH, 0.97f, 0.97f, 0.96f);
        const double beatFrac = snapshot.songPosBeats - std::floor(snapshot.songPosBeats);
        const float fillW = std::clamp(static_cast<float>(beatFrac) * midW, 2.0f, midW);
        addRectPx(batch, RectPx{midX, innerY, fillW, innerH}, viewportW, viewportH, 0.80f, 0.80f, 0.79f);
    }

    if (actualMeterW > 8.0f && innerH > 6.0f) {
        const float channelGap = 3.0f;
        const float channelH = std::max(1.0f, (innerH - channelGap) * 0.5f);

        const float peakL = std::clamp(sanitizePeak(snapshot.masterPeakLeft), 0.0f, 1.0f);
        const float peakR = std::clamp(sanitizePeak(snapshot.masterPeakRight), 0.0f, 1.0f);

        addRectPx(batch, RectPx{meterX, innerY, actualMeterW, channelH}, viewportW, viewportH, 0.97f, 0.97f, 0.96f);
        addRectPx(batch, RectPx{meterX, innerY + channelH + channelGap, actualMeterW, channelH}, viewportW, viewportH, 0.97f, 0.97f, 0.96f);

        const float fillWL = actualMeterW * peakL;
        const float fillWR = actualMeterW * peakR;

        if (fillWL > 0.5f) {
            float r = 0.47f, g = 0.47f, b = 0.46f;
            setMeterColor(peakL, r, g, b);
            addRectPx(batch, RectPx{meterX, innerY, fillWL, channelH}, viewportW, viewportH, r, g, b);
        }
        if (fillWR > 0.5f) {
            float r = 0.47f, g = 0.47f, b = 0.46f;
            setMeterColor(peakR, r, g, b);
            addRectPx(batch, RectPx{meterX, innerY + channelH + channelGap, fillWR, channelH}, viewportW, viewportH, r, g, b);
        }

        // Subtle threshold tick markers at 0.70 and 0.90 across both channels
        // const float totalMeterH = channelH * 2.0f + channelGap;
        // const float tick70X = meterX + actualMeterW * 0.70f;
        // const float tick90X = meterX + actualMeterW * 0.90f;
        // addRectPx(batch, RectPx{tick70X, innerY, 1.5f, totalMeterH}, viewportW, viewportH, 0.65f, 0.65f, 0.64f);
        // addRectPx(batch, RectPx{tick90X, innerY, 1.5f, totalMeterH}, viewportW, viewportH, 0.75f, 0.35f, 0.32f);
    }
}

} // namespace aura::ui

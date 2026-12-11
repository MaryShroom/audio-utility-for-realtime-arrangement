#include "ui/TransportIndicator.hpp"
#include "ui/QuadBatch.hpp"
#include "ui/Layout2D.hpp"

#include <algorithm>
#include <cmath>

namespace aura::ui {

namespace {

float sanitizePeak(float v) noexcept {
    if (!std::isfinite(v) || v <= 0.0f) return 0.0f;
    return std::min(v, 1.5f);
}

} // namespace

void TransportIndicator::render(
    QuadBatch& batch,
    const UiSnapshot& snapshot,
    RectPx bounds,
    int viewportW,
    int viewportH
) const noexcept {
    if (viewportW <= 0 || viewportH <= 0 || bounds.w <= 0.0f || bounds.h <= 0.0f) return;

    const float pad = std::min(6.0f, bounds.h * 0.15f);
    const float innerX = bounds.x + pad;
    const float innerY = bounds.y + pad;
    const float innerW = std::max(0.0f, bounds.w - 2.0f * pad);
    const float innerH = std::max(0.0f, bounds.h - 2.0f * pad);
    if (innerW <= 0.0f || innerH <= 0.0f) return;

    const float statusW = std::clamp(innerW * 0.20f, 48.0f, 200.0f);
    const float statusR = snapshot.playing ? 0.20f : 0.45f;
    const float statusG = snapshot.playing ? 0.75f : 0.48f;
    const float statusB = snapshot.playing ? 0.45f : 0.54f;

    const float gap = 8.0f;
    const float meterAreaW = std::clamp(innerW * 0.28f, 72.0f, 280.0f);
    const float meterX = std::max(innerX + statusW + gap, (innerX + innerW) - meterAreaW);
    const float actualMeterW = std::max(0.0f, (innerX + innerW) - meterX);

    auto meterColor = [](float peak, float& r, float& g, float& b) noexcept {
        if (peak >= 0.90f) {
            r = 0.90f; g = 0.28f; b = 0.24f; // Red (near clip / 0 dBFS)
        } else if (peak >= 0.70f) {
            r = 0.92f; g = 0.74f; b = 0.20f; // Yellow / amber (hot)
        } else {
            r = 0.25f; g = 0.72f; b = 0.45f; // Green (nominal)
        }
    };

    // Transport panel background & play status block
    addRectPx(batch, bounds, viewportW, viewportH, 0.14f, 0.16f, 0.19f);
    addRectPx(batch, RectPx{innerX, innerY, statusW, innerH}, viewportW, viewportH, statusR, statusG, statusB);

    // Stacked L/R master peak meter bars on the right of the transport bar
    if (actualMeterW > 8.0f && innerH > 6.0f) {
        const float channelGap = 3.0f;
        const float channelH = std::max(1.0f, (innerH - channelGap) * 0.5f);

        const float peakL = std::clamp(sanitizePeak(snapshot.masterPeakLeft), 0.0f, 1.0f);
        const float peakR = std::clamp(sanitizePeak(snapshot.masterPeakRight), 0.0f, 1.0f);

        addRectPx(batch, RectPx{meterX, innerY, actualMeterW, channelH}, viewportW, viewportH, 0.10f, 0.11f, 0.13f);
        addRectPx(batch, RectPx{meterX, innerY + channelH + channelGap, actualMeterW, channelH}, viewportW, viewportH, 0.10f, 0.11f, 0.13f);

        const float fillWL = actualMeterW * peakL;
        const float fillWR = actualMeterW * peakR;

        if (fillWL > 0.5f) {
            float r = 0.25f;
            float g = 0.72f;
            float b = 0.45f;
            meterColor(peakL, r, g, b);
            addRectPx(
                batch,
                RectPx{meterX, innerY, fillWL, channelH},
                viewportW,
                viewportH,
                r,
                g,
                b
            );
        }
        if (fillWR > 0.5f) {
            float r = 0.25f;
            float g = 0.72f;
            float b = 0.45f;
            meterColor(peakR, r, g, b);
            addRectPx(
                batch,
                RectPx{meterX, innerY + channelH + channelGap, fillWR, channelH},
                viewportW,
                viewportH,
                r,
                g,
                b
            );
        }
    }
}

} // namespace aura::ui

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

    const float statusW = std::clamp(innerW * 0.22f, 48.0f, 220.0f);
    const float statusR = snapshot.playing ? 0.20f : 0.45f;
    const float statusG = snapshot.playing ? 0.75f : 0.48f;
    const float statusB = snapshot.playing ? 0.45f : 0.54f;

    const std::size_t count = std::min(snapshot.trackCount, kMaxSnapshotTracks);
    float maxPeak = 0.0f;
    for (std::size_t i = 0; i < count; ++i) {
        const float l = sanitizePeak(snapshot.tracks[i].peakLeft);
        const float r = sanitizePeak(snapshot.tracks[i].peakRight);
        maxPeak = std::max(maxPeak, std::max(l, r));
    }

    const float gap = 8.0f;
    const float meterStartX = innerX + statusW + gap;
    const float meterAvailW = std::max(0.0f, (innerX + innerW) - meterStartX);
    const float normalizedPeak = std::clamp(maxPeak, 0.0f, 1.0f);
    const float meterW = meterAvailW * normalizedPeak;

    // Transport panel background & segments
    addRectPx(batch, bounds, viewportW, viewportH, 0.14f, 0.16f, 0.19f);
    addRectPx(batch, RectPx{innerX, innerY, statusW, innerH}, viewportW, viewportH, statusR, statusG, statusB);
    if (meterW > 0.5f) {
        addRectPx(batch, RectPx{meterStartX, innerY, meterW, innerH}, viewportW, viewportH, 0.25f, 0.60f, 0.95f);
    }
}

} // namespace aura::ui

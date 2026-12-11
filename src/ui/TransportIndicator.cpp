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
    int width,
    int height
) const noexcept {
    if (width <= 0 || height <= 0) return;

    const float marginX = std::clamp(static_cast<float>(width) * 0.04f, 8.0f, 32.0f);
    const float barY = std::clamp(static_cast<float>(height) * 0.04f, 8.0f, 24.0f);
    const float barH = std::clamp(static_cast<float>(height) * 0.07f, 24.0f, 44.0f);
    const float barW = std::max(0.0f, static_cast<float>(width) - 2.0f * marginX);
    if (barW <= 0.0f) return;

    const float statusW = std::clamp(barW * 0.25f, 48.0f, 220.0f);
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
    const float meterStartX = marginX + statusW + gap;
    const float meterAvailW = std::max(0.0f, (marginX + barW) - meterStartX);
    const float normalizedPeak = std::clamp(maxPeak, 0.0f, 1.0f);
    const float meterW = meterAvailW * normalizedPeak;

    // Background strip
    addRectPx(batch, RectPx{marginX, barY, barW, barH}, width, height, 0.18f, 0.20f, 0.24f);
    // Play state segment
    addRectPx(batch, RectPx{marginX, barY, statusW, barH}, width, height, statusR, statusG, statusB);
    // Peak meter segment
    if (meterW > 0.5f) {
        addRectPx(batch, RectPx{meterStartX, barY, meterW, barH}, width, height, 0.25f, 0.60f, 0.95f);
    }
}

} // namespace aura::ui

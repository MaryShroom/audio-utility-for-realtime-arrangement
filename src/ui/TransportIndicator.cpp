#include "ui/TransportIndicator.hpp"
#include "ui/QuadBatch.hpp"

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

    const float barBottomY = 0.78f;
    const float barTopY = 0.92f;
    const float leftX = -0.92f;
    const float rightX = 0.92f;

    const float statusRightX = leftX + (rightX - leftX) * 0.25f;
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

    const float meterStartX = statusRightX + 0.04f;
    const float meterMaxWidth = std::max(0.0f, rightX - meterStartX);
    const float normalizedPeak = std::clamp(maxPeak, 0.0f, 1.0f);
    const float meterEndX = meterStartX + meterMaxWidth * normalizedPeak;

    batch.addQuad(leftX, barBottomY, rightX, barTopY, 0.18f, 0.20f, 0.24f);
    batch.addQuad(leftX, barBottomY, statusRightX, barTopY, statusR, statusG, statusB);
    batch.addQuad(meterStartX, barBottomY, meterEndX, barTopY, 0.25f, 0.60f, 0.95f);
}

} // namespace aura::ui

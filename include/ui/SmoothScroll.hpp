#pragma once

#include <algorithm>
#include <cmath>

namespace aura::ui {

// Pixels one wheel notch moves: at most a quarter of what is visible, so small views don't jump.
inline float scrollStep(float maxStepPx, float viewPx) noexcept {
    return std::min(maxStepPx, std::max(8.0f, viewPx * 0.25f));
}

// Moves value part of the way to target. Call once per frame.
inline void glideTo(float& value, float target, float dtSec) noexcept {
    constexpr float kScrollSpeed = 18.0f;   // higher = snappier
    // dtSec is capped so the first frame after idling does not jump most of the way.
    const float blend = 1.0f - std::exp(-kScrollSpeed * std::min(dtSec, 1.0f / 30.0f));
    value += (target - value) * blend;
    if (std::fabs(target - value) < 0.5f) value = target;
}

} // namespace aura::ui

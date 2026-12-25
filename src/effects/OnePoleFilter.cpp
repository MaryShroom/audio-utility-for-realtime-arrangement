#include "effects/OnePoleFilter.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

void OnePoleFilter::prepare(double sampleRate, std::size_t /*maxBlockFrames*/) {
    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 48000.0;
    updateCoefficient();
    reset();
}

void OnePoleFilter::reset() noexcept {
    zLeft_ = 0.0f;
    zRight_ = 0.0f;
}

void OnePoleFilter::setCutoffHz(float cutoffHz) noexcept {
    if (!std::isfinite(cutoffHz)) return;

    const float clamped = std::clamp(cutoffHz, 10.0f, 20000.0f);
    cutoffHz_.store(clamped, std::memory_order_release);
}

float OnePoleFilter::cutoffHz() const noexcept {
    return cutoffHz_.load(std::memory_order_acquire);
}

void OnePoleFilter::setMode(FilterMode mode) noexcept {
    mode_.store(mode, std::memory_order_release);
}

FilterMode OnePoleFilter::mode() const noexcept {
    return mode_.load(std::memory_order_acquire);
}

void OnePoleFilter::updateCoefficient() noexcept {
    const double sr = (sampleRate_ > 0.0) ? sampleRate_ : 48000.0;
    const double maxCutoff = sr * 0.45;
    const double fc = std::clamp(static_cast<double>(cutoffHz()), 10.0, std::max(10.0, maxCutoff));
    const double x = -2.0 * std::numbers::pi_v<double> * fc / sr;
    const float alpha = static_cast<float>(1.0 - std::exp(x));
    coeff_ = std::clamp(alpha, 0.0f, 1.0f);
}

void OnePoleFilter::process(std::span<float> left, std::span<float> right) noexcept {
    if (isBypassed()) return;

    const std::size_t frames = effectiveFrameCount(left, right);
    if (frames == 0) return;

    updateCoefficient();
    const FilterMode activeMode = mode();
    const float alpha = coeff_;

    float zL = zLeft_;
    float zR = zRight_;

    if (activeMode == FilterMode::LowPass) {
        for (std::size_t i = 0; i < frames; ++i) {
            zL += alpha * (left[i] - zL);
            zR += alpha * (right[i] - zR);
            left[i] = zL;
            right[i] = zR;
        }
    } else {
        for (std::size_t i = 0; i < frames; ++i) {
            zL += alpha * (left[i] - zL);
            zR += alpha * (right[i] - zR);
            left[i] = left[i] - zL;
            right[i] = right[i] - zR;
        }
    }

    constexpr float kDenormalThreshold = 1.0e-30f;
    zLeft_ = (std::fabs(zL) < kDenormalThreshold) ? 0.0f : zL;
    zRight_ = (std::fabs(zR) < kDenormalThreshold) ? 0.0f : zR;
}

namespace {
const char* const kFilterModes[] = {"Low-pass", "High-pass"};
}

EffectParamInfo OnePoleFilter::paramInfo(std::size_t index) const noexcept {
    EffectParamInfo i;
    switch (index) {
        case 0:
            i.name = "Mode"; i.kind = EffectParamInfo::Kind::Choice; i.minValue = 0.0f; i.maxValue = 1.0f;
            i.defaultValue = 0.0f; i.choices = kFilterModes; i.choiceCount = 2;
            break;
        case 1:
            i.name = "Cutoff"; i.kind = EffectParamInfo::Kind::Log; i.minValue = 20.0f; i.maxValue = 20000.0f;
            i.defaultValue = 1000.0f; i.unit = "Hz";
            break;
        default: break;
    }
    return i;
}

float OnePoleFilter::param(std::size_t index) const noexcept {
    switch (index) {
        case 0: return mode() == FilterMode::HighPass ? 1.0f : 0.0f;
        case 1: return cutoffHz();
        default: return 0.0f;
    }
}

void OnePoleFilter::setParam(std::size_t index, float value) noexcept {
    switch (index) {
        case 0: setMode(value >= 0.5f ? FilterMode::HighPass : FilterMode::LowPass); break;
        case 1: setCutoffHz(value); break;
        default: break;
    }
}

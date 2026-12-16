#include "effects/StereoDelay.hpp"

#include <algorithm>
#include <cmath>

StereoDelay::StereoDelay(float maxDelaySeconds)
    : maxDelaySeconds_(std::clamp(maxDelaySeconds, 0.05f, 10.0f)) {}

void StereoDelay::prepare(double sampleRate, std::size_t /*maxBlockFrames*/) {
    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 48000.0;
    const std::size_t capacity = static_cast<std::size_t>(
        std::ceil(static_cast<double>(maxDelaySeconds_) * sampleRate_)
    ) + 1;
    const std::size_t safeCapacity = std::max<std::size_t>(capacity, 2);

    leftBuffer_.assign(safeCapacity, 0.0f);
    rightBuffer_.assign(safeCapacity, 0.0f);
    writeIndex_ = 0;
}

void StereoDelay::reset() noexcept {
    std::fill(leftBuffer_.begin(), leftBuffer_.end(), 0.0f);
    std::fill(rightBuffer_.begin(), rightBuffer_.end(), 0.0f);
    writeIndex_ = 0;
}

void StereoDelay::setDelayMs(float delayMs) noexcept {
    if (!std::isfinite(delayMs)) return;

    const float maxMs = maxDelaySeconds_ * 1000.0f;
    delayMs_.store(std::clamp(delayMs, 1.0f, maxMs), std::memory_order_release);
}

float StereoDelay::delayMs() const noexcept {
    return delayMs_.load(std::memory_order_acquire);
}

void StereoDelay::setFeedback(float feedback) noexcept {
    if (!std::isfinite(feedback)) return;

    feedback_.store(std::clamp(feedback, 0.0f, 0.95f), std::memory_order_release);
}

float StereoDelay::feedback() const noexcept {
    return feedback_.load(std::memory_order_acquire);
}

void StereoDelay::setMix(float mix) noexcept {
    if (!std::isfinite(mix)) return;

    mix_.store(std::clamp(mix, 0.0f, 1.0f), std::memory_order_release);
}

float StereoDelay::mix() const noexcept {
    return mix_.load(std::memory_order_acquire);
}

std::size_t StereoDelay::delaySamples() const noexcept {
    if (leftBuffer_.empty()) return 0;

    const double samples = (static_cast<double>(delayMs()) * 0.001) * sampleRate_;
    const std::size_t maxDelay = leftBuffer_.size() - 1;
    return std::clamp<std::size_t>(static_cast<std::size_t>(std::llround(samples)), 1, maxDelay);
}

void StereoDelay::process(std::span<float> left, std::span<float> right) noexcept {
    if (isBypassed() || leftBuffer_.empty() || rightBuffer_.empty()) return;

    const std::size_t frames = effectiveFrameCount(left, right);
    if (frames == 0) return;

    const std::size_t capacity = leftBuffer_.size();
    const std::size_t dSamples = delaySamples();
    const float fb = feedback();
    const float wetMix = mix();
    const float dryMix = 1.0f - wetMix;

    std::size_t wIdx = writeIndex_;

    for (std::size_t i = 0; i < frames; ++i) {
        const std::size_t rIdx = (wIdx + capacity - dSamples) % capacity;

        const float dryL = std::isfinite(left[i]) ? left[i] : 0.0f;
        const float dryR = std::isfinite(right[i]) ? right[i] : 0.0f;

        const float delayedL = std::isfinite(leftBuffer_[rIdx]) ? leftBuffer_[rIdx] : 0.0f;
        const float delayedR = std::isfinite(rightBuffer_[rIdx]) ? rightBuffer_[rIdx] : 0.0f;

        const float nextL = dryL + delayedL * fb;
        const float nextR = dryR + delayedR * fb;
        leftBuffer_[wIdx] = std::isfinite(nextL) ? std::clamp(nextL, -8.0f, 8.0f) : 0.0f;
        rightBuffer_[wIdx] = std::isfinite(nextR) ? std::clamp(nextR, -8.0f, 8.0f) : 0.0f;

        left[i] = dryL * dryMix + delayedL * wetMix;
        right[i] = dryR * dryMix + delayedR * wetMix;

        wIdx = (wIdx + 1) % capacity;
    }

    writeIndex_ = wIdx;
}

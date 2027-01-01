#include "LatencyCompensator.hpp"

#include <algorithm>
#include <memory>
#include <limits>

void SampleDelayLine::prepare(std::size_t maxDelaySamples) {
    const std::size_t maxAllowed = (std::numeric_limits<std::size_t>::max)() - 1;
    maxDelaySamples_ = std::min(maxDelaySamples, maxAllowed);
    const std::size_t ringSize = maxDelaySamples_ + 1;
    leftBuf_.assign(ringSize, 0.0f);
    rightBuf_.assign(ringSize, 0.0f);
    writePos_ = 0;
    if (delaySamples_ > maxDelaySamples_) delaySamples_ = maxDelaySamples_;
}

void SampleDelayLine::clear() noexcept {
    std::fill(leftBuf_.begin(), leftBuf_.end(), 0.0f);
    std::fill(rightBuf_.begin(), rightBuf_.end(), 0.0f);
    writePos_ = 0;
}

void SampleDelayLine::setDelaySamples(std::size_t delaySamples) noexcept {
    delaySamples_ = std::min(delaySamples, maxDelaySamples_);
}

void SampleDelayLine::process(std::span<float> left, std::span<float> right) noexcept {
    const std::size_t n = std::min(left.size(), right.size());
    if (n == 0 || leftBuf_.empty() || rightBuf_.empty()) return;

    const std::size_t ringSize = leftBuf_.size();
    if (delaySamples_ == 0) {
        for (std::size_t i = 0; i < n; ++i) {
            leftBuf_[writePos_] = left[i];
            rightBuf_[writePos_] = right[i];
            writePos_ = (writePos_ + 1) % ringSize;
        }
        return;
    }

    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t readPos = (writePos_ + ringSize - delaySamples_) % ringSize;
        const float delayedL = leftBuf_[readPos];
        const float delayedR = rightBuf_[readPos];

        leftBuf_[writePos_] = left[i];
        rightBuf_[writePos_] = right[i];
        writePos_ = (writePos_ + 1) % ringSize;

        left[i] = delayedL;
        right[i] = delayedR;
    }
}

void SampleDelayLine::processDelayed(std::size_t want, bool& hot, std::span<float> left, std::span<float> right) noexcept {
    want = std::min(want, maxDelaySamples_);
    if (want != delaySamples_) {
        // Coming from no delay, the ring may hold old sound: drop it before it is read again.
        if (delaySamples_ == 0) clear();
        delaySamples_ = want;
    }
    if (want == 0) {
        hot = false;
        return;
    }
    process(left, right);
    hot = true;
}

void SampleDelayLine::forget(bool& hot) noexcept {
    if (!hot) return;
    clear();
    hot = false;
}

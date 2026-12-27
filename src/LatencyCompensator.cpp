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

LatencyCompensator::LatencyCompensator(std::size_t numChannels) {
    resize(numChannels);
}

void LatencyCompensator::resize(std::size_t numChannels) {
    channels_.clear();
    channels_.reserve(numChannels);
    for (std::size_t i = 0; i < numChannels; ++i) {
        channels_.push_back(std::make_unique<ChannelSlot>());
    }
    maxLatencySamples_.store(0, std::memory_order_release);
}

void LatencyCompensator::prepareDelayLines(std::size_t maxDelaySamples) {
    for (auto& slot : channels_) {
        slot->delayLine.prepare(maxDelaySamples);
        const std::size_t delay = slot->compensationDelay.load(std::memory_order_acquire);
        slot->delayLine.setDelaySamples(delay);
    }
}

void LatencyCompensator::setReportedLatency(std::size_t channelIndex, std::size_t latencySamples) noexcept {
    if (channelIndex >= channels_.size()) return;
    channels_[channelIndex]->reportedLatency.store(latencySamples, std::memory_order_release);
}

std::size_t LatencyCompensator::reportedLatency(std::size_t channelIndex) const noexcept {
    if (channelIndex >= channels_.size()) return 0;
    return channels_[channelIndex]->reportedLatency.load(std::memory_order_acquire);
}

void LatencyCompensator::setChannelEnabled(std::size_t channelIndex, bool enabled) noexcept {
    if (channelIndex >= channels_.size()) return;
    channels_[channelIndex]->enabled.store(enabled, std::memory_order_release);
}

bool LatencyCompensator::isChannelEnabled(std::size_t channelIndex) const noexcept {
    if (channelIndex >= channels_.size()) return false;
    return channels_[channelIndex]->enabled.load(std::memory_order_acquire);
}

void LatencyCompensator::recalculateCompensation() noexcept {
    std::size_t maxLat = 0;
    for (const auto& slot : channels_) {
        if (!slot->enabled.load(std::memory_order_acquire)) continue;
        maxLat = std::max(maxLat, slot->reportedLatency.load(std::memory_order_acquire));
    }

    maxLatencySamples_.store(maxLat, std::memory_order_release);

    for (const auto& slot : channels_) {
        if (!slot->enabled.load(std::memory_order_acquire)) {
            slot->compensationDelay.store(0, std::memory_order_release);
            slot->delayLine.setDelaySamples(0);
            continue;
        }
        const std::size_t rep = slot->reportedLatency.load(std::memory_order_acquire);
        const std::size_t comp = (maxLat >= rep) ? (maxLat - rep) : 0;
        slot->compensationDelay.store(comp, std::memory_order_release);
        slot->delayLine.setDelaySamples(comp);
    }
}

std::size_t LatencyCompensator::syncClapPluginLatency(
    std::size_t channelIndex,
    const ClapPluginInstance& plugin,
    bool autoPrepareDelayLines
) {
    const std::size_t latency = plugin.isValid()
        ? static_cast<std::size_t>(plugin.getReportedLatencySamples())
        : 0u;

    if (channelIndex >= channels_.size()) {
        return latency;
    }

    setReportedLatency(channelIndex, latency);
    recalculateCompensation();

    const std::size_t requiredMax = maxLatencySamples();
    if (autoPrepareDelayLines && requiredMax > 0) {
        std::size_t currentMax = 0;
        for (const auto& slot : channels_) {
            currentMax = std::max(currentMax, slot->delayLine.maxDelaySamples());
        }
        if (currentMax < requiredMax) {
            prepareDelayLines(requiredMax);
        }
    }

    return latency;
}

std::size_t LatencyCompensator::compensationDelay(std::size_t channelIndex) const noexcept {
    if (channelIndex >= channels_.size()) return 0;
    return channels_[channelIndex]->compensationDelay.load(std::memory_order_acquire);
}

void LatencyCompensator::compensateChannel(
    std::size_t channelIndex,
    std::span<float> left,
    std::span<float> right
) noexcept {
    if (channelIndex >= channels_.size()) return;
    ChannelSlot& slot = *channels_[channelIndex];
    if (!slot.enabled.load(std::memory_order_acquire)) return;

    const std::size_t desiredDelay = slot.compensationDelay.load(std::memory_order_acquire);
    slot.delayLine.setDelaySamples(desiredDelay);
    slot.delayLine.process(left, right);
}

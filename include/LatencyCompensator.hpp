#pragma once

#include "ClapHost.hpp"

#include <atomic>
#include <cstddef>
#include <span>
#include <vector>
#include <memory>

class SampleDelayLine {
public:
    void prepare(std::size_t maxDelaySamples);
    void clear() noexcept;

    void setDelaySamples(std::size_t delaySamples) noexcept;
    [[nodiscard]] std::size_t delaySamples() const noexcept { return delaySamples_; }
    [[nodiscard]] std::size_t maxDelaySamples() const noexcept { return maxDelaySamples_; }

    // Zero-allocation audio-thread processing
    void process(std::span<float> left, std::span<float> right) noexcept;

    // Audio thread. One block through the line with `want` samples of delay (at most maxDelaySamples()).
    // 0 = pass through without touching the ring, which is cleared when a delay starts. `hot` says the
    // line holds sound.
    void processDelayed(std::size_t want, bool& hot, std::span<float> left, std::span<float> right) noexcept;
    // Audio thread. The line was not fed (muted, silent, stopped): forget what it holds, so old sound
    // is not played when it is used again.
    void forget(bool& hot) noexcept;

private:
    std::vector<float> leftBuf_;
    std::vector<float> rightBuf_;
    std::size_t maxDelaySamples_{0};
    std::size_t delaySamples_{0};
    std::size_t writePos_{0};
};

class LatencyCompensator {
public:
    explicit LatencyCompensator(std::size_t numChannels = 0);

    void resize(std::size_t numChannels);
    void prepareDelayLines(std::size_t maxDelaySamples);

    void setReportedLatency(std::size_t channelIndex, std::size_t latencySamples) noexcept;
    [[nodiscard]] std::size_t reportedLatency(std::size_t channelIndex) const noexcept;

    void setChannelEnabled(std::size_t channelIndex, bool enabled) noexcept;
    [[nodiscard]] bool isChannelEnabled(std::size_t channelIndex) const noexcept;

    // Call on control/setup thread when latencies or active channels change
    void recalculateCompensation() noexcept;

    // Queries plugin.getReportedLatencySamples(), updates channel latency, recalculates
    // alignment delays, and optionally expands delay lines if needed (control thread).
    std::size_t syncClapPluginLatency(
        std::size_t channelIndex,
        const ClapPluginInstance& plugin,
        bool autoPrepareDelayLines = true
    );

    [[nodiscard]] std::size_t maxLatencySamples() const noexcept {
        return maxLatencySamples_.load(std::memory_order_acquire);
    }
    [[nodiscard]] std::size_t compensationDelay(std::size_t channelIndex) const noexcept;

    // Zero-allocation audio-thread alignment for a channel's stereo buffer
    void compensateChannel(
        std::size_t channelIndex,
        std::span<float> left,
        std::span<float> right
    ) noexcept;

private:
    struct ChannelSlot {
        std::atomic<std::size_t> reportedLatency{0};
        std::atomic<std::size_t> compensationDelay{0};
        std::atomic<bool> enabled{true};
        SampleDelayLine delayLine;
    };

    std::vector<std::unique_ptr<ChannelSlot>> channels_;
    std::atomic<std::size_t> maxLatencySamples_{0};
};

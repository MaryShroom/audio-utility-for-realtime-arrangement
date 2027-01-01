#pragma once

// Stereo delay line used for plugin delay compensation. prepare() allocates; processing does not.

#include <cstddef>
#include <span>
#include <vector>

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

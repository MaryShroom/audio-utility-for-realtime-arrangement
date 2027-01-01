#pragma once

// Stereo feedback delay. The line is allocated in prepare(); a new time applies at the next block, unsmoothed.

#include "effects/AudioEffect.hpp"

#include <atomic>
#include <cstddef>
#include <span>
#include <vector>

class StereoDelay final : public AudioEffect {
public:
    explicit StereoDelay(float maxDelaySeconds = 2.0f);

    [[nodiscard]] const char* typeKey() const noexcept override { return "delay"; }
    [[nodiscard]] const char* typeName() const noexcept override { return "Delay"; }
    [[nodiscard]] std::size_t paramCount() const noexcept override { return 3; }   // time, feedback, mix
    [[nodiscard]] EffectParamInfo paramInfo(std::size_t index) const noexcept override;
    [[nodiscard]] float param(std::size_t index) const noexcept override;
    void setParam(std::size_t index, float value) noexcept override;

    void prepare(double sampleRate, std::size_t maxBlockFrames) override;
    void reset() noexcept override;
    void process(std::span<float> left, std::span<float> right) noexcept override;

    void setDelayMs(float delayMs) noexcept;
    [[nodiscard]] float delayMs() const noexcept;

    void setFeedback(float feedback) noexcept;
    [[nodiscard]] float feedback() const noexcept;

    void setMix(float mix) noexcept;
    [[nodiscard]] float mix() const noexcept;

private:
    [[nodiscard]] std::size_t delaySamples() const noexcept;

    float maxDelaySeconds_{2.0f};
    double sampleRate_{48000.0};
    bool wasBypassed_{false};   // audio thread only

    std::vector<float> leftBuffer_;
    std::vector<float> rightBuffer_;
    std::size_t writeIndex_{0};

    std::atomic<float> delayMs_{250.0f};
    std::atomic<float> feedback_{0.35f};
    std::atomic<float> mix_{0.35f};
};

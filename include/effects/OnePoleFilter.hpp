#pragma once

// Stereo 6 dB/octave low-pass or high-pass. The coefficient is recomputed once per block.

#include "effects/AudioEffect.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>

enum class FilterMode : uint8_t {
    LowPass = 0,
    HighPass = 1
};

class OnePoleFilter final : public AudioEffect {
public:
    OnePoleFilter() = default;

    [[nodiscard]] const char* typeKey() const noexcept override { return "filter"; }
    [[nodiscard]] const char* typeName() const noexcept override { return "Filter"; }
    [[nodiscard]] std::size_t paramCount() const noexcept override { return 2; }   // mode, cutoff
    [[nodiscard]] EffectParamInfo paramInfo(std::size_t index) const noexcept override;
    [[nodiscard]] float param(std::size_t index) const noexcept override;
    void setParam(std::size_t index, float value) noexcept override;

    void prepare(double sampleRate, std::size_t maxBlockFrames) override;
    void reset() noexcept override;
    void process(std::span<float> left, std::span<float> right) noexcept override;

    void setCutoffHz(float cutoffHz) noexcept;
    [[nodiscard]] float cutoffHz() const noexcept;

    void setMode(FilterMode mode) noexcept;
    [[nodiscard]] FilterMode mode() const noexcept;

private:
    void updateCoefficient() noexcept;

    double sampleRate_{48000.0};
    float coeff_{0.0f};
    float zLeft_{0.0f};
    float zRight_{0.0f};

    std::atomic<float> cutoffHz_{1000.0f};
    std::atomic<FilterMode> mode_{FilterMode::LowPass};
};

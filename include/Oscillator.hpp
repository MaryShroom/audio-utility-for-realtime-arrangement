#pragma once

#include <cstddef>
#include <span>
#include <atomic>

enum class Waveform {
    Sine,
    Square,
    Sawtooth,
    Triangle
};

class Oscillator {
public:
    Oscillator(float frequency, float sampleRate, float gain = 0.2f, Waveform waveform = Waveform::Sine);

    // Disable copying
    Oscillator(const Oscillator&) = delete;
    Oscillator& operator=(const Oscillator&) = delete;

    // Disable moving (phase state is tied to in-place audio rendering)
    Oscillator(Oscillator&&) = delete;
    Oscillator& operator=(Oscillator&&) = delete;

    void setFreq(float frequency) noexcept;
    void setGain(float gain) noexcept;
    void setWaveform(Waveform waveform) noexcept;

    float frequency() const noexcept;
    float gain() const noexcept;
    Waveform waveform() const noexcept;

    void fillBuffer(std::span<float> monoSamples) noexcept;

private:
    std::atomic<float> frequency_{440.0f};
    std::atomic<float> gain_{0.2f};
    std::atomic<Waveform> waveform_{Waveform::Sine};

    float sampleRate_ = 48000.0f;
    float phase_ = 0.0f;

    float sampleAtPhase(Waveform wf,float t) const noexcept;
};

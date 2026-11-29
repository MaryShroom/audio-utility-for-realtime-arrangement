#pragma once

#include <cstddef>
#include <span>

enum class Waveform {
    Sine,
    Square,
    Sawtooth,
    Triangle
};

class Oscillator {
public:
    Oscillator(float frequency, float sampleRate, float gain = 0.2f, Waveform waveform = Waveform::Sine);

    void setFreq(float frequency) noexcept;
    void setGain(float gain) noexcept;
    void setWaveform(Waveform waveform) noexcept;

    float frequency() const noexcept { return frequency_; }
    float gain() const noexcept { return gain_; }
    Waveform waveform() const noexcept { return waveform_; }

    void fillBuffer(std::span<float> monoSamples) noexcept;

private:
    float frequency_ = 440.0f;
    float sampleRate_ = 48000.0f;
    float gain_ = 0.2f;
    float phase_ = 0.0f;
    float phaseIncrement_ = 0.0f;

    Waveform waveform_ = Waveform::Sine;

    void updateIncrement() noexcept;
    float sampleAtPhase(float t) const noexcept;
};

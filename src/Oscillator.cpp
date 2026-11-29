#include "Oscillator.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

Oscillator::Oscillator(float frequency, float sampleRate, float gain, Waveform waveform)
    : frequency_(frequency), sampleRate_(sampleRate), gain_(gain), waveform_(waveform) {
    updateIncrement();
}

void Oscillator::setFreq(float frequency) noexcept {
    frequency_ = std::max(0.0f, frequency);
    updateIncrement();
}

void Oscillator::setGain(float gain) noexcept {
    gain_ = gain;
}

void Oscillator::setWaveform(Waveform waveform) noexcept {
    waveform_ = waveform;
}

void Oscillator::updateIncrement() noexcept {
    phaseIncrement_ = frequency_ / sampleRate_;
}

void Oscillator::fillBuffer(std::span<float> monoSamples) noexcept {
    for (float& sample : monoSamples) {
        const float raw = sampleAtPhase(phase_) * gain_;
        sample = std::clamp(raw, -1.0f, 1.0f); // Clipping protection

        phase_ += phaseIncrement_;
        while (phase_ >= 1.0f) phase_ -= 1.0f;
    }
}

float Oscillator::sampleAtPhase(float t) const noexcept {
    constexpr float twoPi = 2.0f * std::numbers::pi_v<float>;

    switch (waveform_) {
        case Waveform::Sine:
            return std::sin(twoPi * t);
        case Waveform::Square:
            return (t < 0.5f) ? 1.0f : -1.0f;
        case Waveform::Sawtooth:
            return 2.0f * t - 1.0f;
        case Waveform::Triangle:
            return 1.0f - 4.0f * std::abs(t - 0.5f);
    }
    return 0.0f;
}

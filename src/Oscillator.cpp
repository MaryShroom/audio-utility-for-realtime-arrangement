#include "Oscillator.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

Oscillator::Oscillator(float frequency, float sampleRate, float gain, Waveform waveform)
    : frequency_(std::max(0.0f, frequency)),
      gain_(std::max(0.0f, gain)),
      waveform_(waveform),
      sampleRate_(sampleRate > 0.0f ? sampleRate : 48000.0f),
      phase_(0.0f) {}

void Oscillator::setFreq(float frequency) noexcept {
    frequency_.store(std::max(0.0f, frequency), std::memory_order_release);
}

void Oscillator::setGain(float gain) noexcept {
    gain_.store(std::max(0.0f, gain), std::memory_order_release);
}

void Oscillator::setWaveform(Waveform waveform) noexcept {
    waveform_.store(waveform, std::memory_order_release);
}

float Oscillator::frequency() const noexcept {
    return frequency_.load(std::memory_order_acquire);
}

float Oscillator::gain() const noexcept {
    return gain_.load(std::memory_order_acquire);
}

Waveform Oscillator::waveform() const noexcept {
    return waveform_.load(std::memory_order_acquire);
}

void Oscillator::fillBuffer(std::span<float> monoSamples) noexcept {
    const float rawFreq = frequency_.load(std::memory_order_acquire);
    const float nyquist = sampleRate_ * 0.5f;
    const float freq = std::clamp(rawFreq, 0.0f, nyquist);
    const float gain = std::max(0.0f, gain_.load(std::memory_order_acquire));
    const Waveform wf = waveform_.load(std::memory_order_acquire);
    const float phaseIncrement = freq / sampleRate_;

    for (float& sample : monoSamples) {
        const float raw = sampleAtPhase(wf, phase_) * gain;
        sample = std::clamp(raw, -1.0f, 1.0f); // Clipping protection

        phase_ += phaseIncrement;
        while (phase_ >= 1.0f) phase_ -= 1.0f;
    }
}

float Oscillator::sampleAtPhase(Waveform wf, float t) const noexcept {
    constexpr float twoPi = 2.0f * std::numbers::pi_v<float>;

    switch (wf) {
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

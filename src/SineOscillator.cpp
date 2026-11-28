#include "SineOscillator.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

SineOscillator::SineOscillator(float frequency, float sampleRate, float gain)
    : frequency_(frequency), sampleRate_(sampleRate), gain_(gain) {
    updateIncrement();
}

void SineOscillator::setFreq(float frequency) {
    frequency_ = frequency;
    updateIncrement();
}

void SineOscillator::setGain(float gain) {
    gain_ = gain;
}

void SineOscillator::updateIncrement() {
    constexpr float twoPi = 2.0f * std::numbers::pi_v<float>;
    phaseIncrement_ = (twoPi * frequency_) / sampleRate_;
}

void SineOscillator::fillBuffer(std::span<float> monoSamples) {
    constexpr float twoPi = 2.0f * std::numbers::pi_v<float>;

    for (float& sample : monoSamples) {
        float out = std::sin(phase_) * gain_;
        sample = std::clamp(out, -1.0f, 1.0f); // Clipping protection

        phase_ += phaseIncrement_;
        if (phase_ >= twoPi) phase_ -= twoPi; // Wrap phase so float precision stays accurate
    }
}

#pragma once

#include <cstddef>
#include <span>

class SineOscillator {
public:
    SineOscillator(float frequency, float sampleRate, float gain = 0.2f);

    void setFreq(float frequency);
    void setGain(float gain);

    void fillBuffer(std::span<float> monoSamples);

private:
    float frequency_ = 440.0f;
    float sampleRate_ = 48000.0f;
    float gain_ = 0.2f;
    float phase_ = 0.0f;
    float phaseIncrement_ = 0.0f;

    void updateIncrement();
};

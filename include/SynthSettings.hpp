#pragma once

#include "PolySynth.hpp"

#include <algorithm>
#include <cmath>

// The sound of one MIDI track's built-in synth: the waveform and the four ADSR numbers (seconds, sustain 0..1).
// The defaults are the PolySynth's own, so a track that was never touched sounds as before.
struct SynthSettings {
    static constexpr float kMinSeconds = 0.0005f;   // PolySynth does not go below this
    static constexpr float kMaxAttack = 5.0f;
    static constexpr float kMaxDecay = 5.0f;
    static constexpr float kMaxRelease = 10.0f;

    SynthWaveform wave{SynthWaveform::Sawtooth};
    float attack{0.01f};
    float decay{0.1f};
    float sustain{0.7f};
    float release{0.2f};

    [[nodiscard]] bool operator==(const SynthSettings&) const noexcept = default;

    // A damaged value (NaN, out of range) becomes the nearest sane one; NaN becomes the default.
    [[nodiscard]] SynthSettings sanitized() const noexcept {
        const SynthSettings d;
        const auto fix = [](float v, float def, float lo, float hi) { return std::isfinite(v) ? std::clamp(v, lo, hi) : def; };
        SynthSettings s;
        s.wave = static_cast<std::uint8_t>(wave) <= static_cast<std::uint8_t>(SynthWaveform::Triangle) ? wave : d.wave;
        s.attack = fix(attack, d.attack, kMinSeconds, kMaxAttack);
        s.decay = fix(decay, d.decay, kMinSeconds, kMaxDecay);
        s.sustain = fix(sustain, d.sustain, 0.0f, 1.0f);
        s.release = fix(release, d.release, kMinSeconds, kMaxRelease);
        return s;
    }
};

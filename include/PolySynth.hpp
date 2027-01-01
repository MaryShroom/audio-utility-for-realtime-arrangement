#pragma once

// Polyphonic synth with ADSR. Not thread-safe: only the rendering thread may drive it.

#include "MidiInput.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>

enum class SynthWaveform : std::uint8_t {
    Sine,
    Sawtooth,
    Square,
    Triangle
};

[[nodiscard]] inline float midiNoteToFreq(std::uint8_t midiNote) noexcept {
    const float note = static_cast<float>(midiNote & 0x7Fu);
    return 440.0f * std::exp2((note - 69.0f) / 12.0f);
}

class AdsrEnvelope {
public:
    enum class Stage : std::uint8_t {
        Idle,
        Attack,
        Decay,
        Sustain,
        Release
    };

    void setSampleRate(double sampleRate) noexcept {
        sampleRate_ = (sampleRate > 0.0) ? sampleRate : 48000.0;
        recalcRates();
    }

    void setParameters(float attackSec, float decaySec, float sustainLevel, float releaseSec) noexcept {
        attackSec_ = std::max(0.0005f, attackSec);
        decaySec_ = std::max(0.0005f, decaySec);
        sustain_ = std::clamp(sustainLevel, 0.0f, 1.0f);
        releaseSec_ = std::max(0.0005f, releaseSec);
        recalcRates();
    }

    void noteOn() noexcept {
        stage_ = Stage::Attack;
    }

    void noteOff() noexcept {
        if (stage_ == Stage::Idle) return;
        releaseStep_ = std::max(0.0001f, level_) /
        std::max(1.0f, releaseSec_ * static_cast<float>(sampleRate_));
        stage_ = Stage::Release;
    }

    void reset() noexcept {
        stage_ = Stage::Idle;
        level_ = 0.0f;
    }

    [[nodiscard]] bool isActive() const noexcept {
        return stage_ != Stage::Idle;
    }

    [[nodiscard]] Stage stage() const noexcept {
        return stage_;
    }

    [[nodiscard]] float level() const noexcept {
        return level_;
    }

    [[nodiscard]] float process() noexcept {
        switch (stage_) {
            case Stage::Idle:
                level_ = 0.0f;
                return 0.0f;

            case Stage::Attack:
                level_ += attackStep_;
                if (level_ >= 1.0f) {
                    level_ = 1.0f;
                    stage_ = Stage::Decay;
                }
                return level_;

            case Stage::Decay:
                level_ -= decayStep_;
                if (level_ <= sustain_) {
                    level_ = sustain_;
                    stage_ = Stage::Sustain;
                }
                return level_;

            case Stage::Sustain:
                level_ = sustain_;
                return level_;

            case Stage::Release:
                level_ -= releaseStep_;
                if (level_ <= 0.0f) {
                    level_ = 0.0f;
                    stage_ = Stage::Idle;
                }
                return level_;
        }
        return 0.0f;
    }

private:
    void recalcRates() noexcept {
        const float sr = static_cast<float>(sampleRate_);
        attackStep_ = 1.0f / std::max(1.0f, attackSec_ * sr);
        const float decaySpan = std::max(0.0001f, 1.0f - sustain_);
        decayStep_ = decaySpan / std::max(1.0f, decaySec_ * sr);
        const float startRelease = std::max(level_, sustain_);
        releaseStep_ = std::max(0.0001f, startRelease) / std::max(1.0f, releaseSec_ * sr);
    }

    double sampleRate_{48000.0};
    float attackSec_{0.01f};
    float decaySec_{0.1f};
    float sustain_{0.7f};
    float releaseSec_{0.2f};

    float attackStep_{0.001f};
    float decayStep_{0.001f};
    float releaseStep_{0.001f};

    Stage stage_{Stage::Idle};
    float level_{0.0f};
};

struct SynthVoice {
    bool active{false};
    std::uint8_t note{0};
    std::uint8_t channel{0};
    float velocityGain{0.0f};
    float phase{0.0f};       // [0.0, 1.0)
    float phaseDelta{0.0f};  // cycles per sample
    bool sustained{false};   // the key is up but the pedal holds the note: released when the pedal goes up
    std::uint64_t age{0};
    AdsrEnvelope env{};
};

template <std::size_t MaxVoices = 16>
class PolySynth {
public:
    static_assert(MaxVoices > 0, "MaxVoices must be greater than zero");

    PolySynth() = default;

    void prepare(double sampleRate) noexcept {
        sampleRate_ = (sampleRate > 0.0) ? sampleRate : 48000.0;
        smooth_ = 1.0f - std::exp(-1.0f / static_cast<float>(0.005 * sampleRate_));   // ~5 ms
        for (auto& voice : voices_) {
            voice.sustained = false;
            voice.env.setSampleRate(sampleRate_);
            voice.env.setParameters(attackSec_, decaySec_, sustain_, releaseSec_);
            voice.env.reset();
            voice.active = false;
            voice.phase = 0.0f;
            voice.age = 0;
        }
    }

    void setWaveform(SynthWaveform wf) noexcept {
        waveform_ = wf;
    }

    void setAdsr(float attackSec, float decaySec, float sustainLevel, float releaseSec) noexcept {
        if (!std::isfinite(attackSec) || !std::isfinite(decaySec) ||
            !std::isfinite(sustainLevel) || !std::isfinite(releaseSec))
            return;

        attackSec_ = std::max(0.0005f, attackSec);
        decaySec_ = std::max(0.0005f, decaySec);
        sustain_ = std::clamp(sustainLevel, 0.0f, 1.0f);
        releaseSec_ = std::max(0.0005f, releaseSec);
        for (auto& voice : voices_) {
            voice.env.setParameters(attackSec_, decaySec_, sustain_, releaseSec_);
        }
    }

    void setMasterGain(float gain) noexcept {
        masterGain_ = std::max(0.0f, gain);
    }

    void handleMidiEvent(const MidiEvent& ev) noexcept {
        switch (ev.type) {
            case MidiEventType::NoteOn: {
                if (ev.data2 == 0)
                    noteOff(ev.channel, ev.data1);
                else
                    noteOn(ev.channel, ev.data1, ev.data2);
                break;
            }
            case MidiEventType::NoteOff:
                noteOff(ev.channel, ev.data1);
                break;
            case MidiEventType::ControlChange:
                // Example: CC 7 = channel/synth volume
                if (ev.data1 == 7u) {
                    const float norm = static_cast<float>(ev.data2 & 0x7Fu) / 127.0f;
                    setMasterGain(norm);
                } else if (ev.data1 == 64u) {
                    setSustain(ev.data2 >= 64u);   // the pedal
                } else if (ev.data1 == 1u) {
                    setModWheel(static_cast<float>(ev.data2 & 0x7Fu) / 127.0f);
                }
                break;
            case MidiEventType::PitchBend:   // data1 = low 7 bits, data2 = high 7 bits, 8192 = centre
                setPitchBend14(static_cast<int>(ev.data1 & 0x7Fu) | (static_cast<int>(ev.data2 & 0x7Fu) << 7));
                break;
        }
    }

    void noteOn(std::uint8_t channel, std::uint8_t pitch, std::uint8_t velocity) noexcept {
        const std::uint8_t safePitch = static_cast<std::uint8_t>(pitch & 0x7Fu);
        const std::uint8_t safeVel = static_cast<std::uint8_t>(velocity & 0x7Fu);
        const std::uint8_t safeCh = static_cast<std::uint8_t>(channel & 0x0Fu);

        SynthVoice& voice = allocateVoice();
        voice.active = true;
        voice.note = safePitch;
        voice.channel = safeCh;
        voice.velocityGain = static_cast<float>(safeVel) / 127.0f;
        voice.phase = 0.0f;
        voice.sustained = false;
        const float freq = midiNoteToFreq(safePitch);
        voice.phaseDelta = freq / static_cast<float>(sampleRate_);
        voice.age = ++ageCounter_;
        voice.env.setParameters(attackSec_, decaySec_, sustain_, releaseSec_);
        voice.env.noteOn();
    }

    void noteOff(std::uint8_t channel, std::uint8_t pitch) noexcept {
        const std::uint8_t safePitch = static_cast<std::uint8_t>(pitch & 0x7Fu);
        const std::uint8_t safeCh = static_cast<std::uint8_t>(channel & 0x0Fu);

        for (auto& voice : voices_) {
            if (voice.active && voice.note == safePitch && voice.channel == safeCh &&
                voice.env.stage() != AdsrEnvelope::Stage::Release) {
                if (sustainDown_) voice.sustained = true;   // the pedal holds it
                else voice.env.noteOff();
            }
        }
    }

    // The sustain pedal: while it is down a released key keeps sounding; the pedal going up lets those notes go.
    void setSustain(bool down) noexcept {
        sustainDown_ = down;
        if (down) return;
        for (auto& voice : voices_) {
            if (voice.sustained) {
                voice.sustained = false;
                if (voice.active && voice.env.stage() != AdsrEnvelope::Stage::Release) voice.env.noteOff();
            }
        }
    }
    [[nodiscard]] bool sustainDown() const noexcept { return sustainDown_; }
    // Pitch wheel, -1..1 (or 0..16383 with 8192 = centre): +-2 semitones. Glides over a few ms so it does not click.
    void setPitchBendNorm(float norm) noexcept {
        bendTarget_ = std::isfinite(norm) ? std::clamp(norm, -1.0f, 1.0f) * kBendSemitones : 0.0f;
    }
    void setPitchBend14(int value) noexcept { setPitchBendNorm(static_cast<float>(value - 8192) / 8192.0f); }
    // Mod wheel, 0..1: depth of a gentle vibrato (up to +-0.5 semitone at 5.5 Hz).
    void setModWheel(float norm) noexcept {
        modTarget_ = std::clamp(norm, 0.0f, 1.0f);
    }
    // Pedal up, wheels centred (the notes are not touched).
    void resetControllers() noexcept {
        setSustain(false);
        bendTarget_ = 0.0f;
        modTarget_ = 0.0f;
    }

    // Any voice still making sound (held, or ringing out its release).
    [[nodiscard]] bool anyActive() const noexcept {
        for (const auto& voice : voices_) {
            if (voice.active) return true;
        }
        return false;
    }

    void allNotesOff() noexcept {
        for (auto& voice : voices_) {
            voice.sustained = false;
            if (voice.active && voice.env.stage() != AdsrEnvelope::Stage::Release) {
                voice.env.noteOff();
            }
        }
    }

    void reset() noexcept {
        for (auto& voice : voices_) {
            voice.env.reset();
            voice.active = false;
            voice.note = 0;
            voice.channel = 0;
            voice.velocityGain = 0.0f;
            voice.phase = 0.0f;
            voice.phaseDelta = 0.0f;
            voice.sustained = false;
            voice.age = 0;
        }
        ageCounter_ = 0;
        sustainDown_ = false;
        bendTarget_ = bendCur_ = 0.0f;
        modTarget_ = modCur_ = 0.0f;
    }

    // Renders mono samples into `outMono` for `numFrames`.
    // Optional `events` are dispatched at their `sampleOffset` within `[0, numFrames)`.
    void renderBlock(
        std::span<float> outMono,
        std::size_t numFrames,
        std::span<const MidiEvent> events = {}
    ) noexcept {
        const std::size_t count = std::min(numFrames, outMono.size());
        if (count == 0) return;

        std::fill_n(outMono.begin(), count, 0.0f);

        std::size_t nextEventIdx = 0;
        const std::size_t totalEvents = events.size();

        for (std::size_t frame = 0; frame < count; ++frame) {
            while (nextEventIdx < totalEvents && events[nextEventIdx].sampleOffset <= frame) {
                handleMidiEvent(events[nextEventIdx]);
                ++nextEventIdx;
            }

            // Pitch wheel and vibrato: one factor for all voices, smoothed per sample.
            bendCur_ += (bendTarget_ - bendCur_) * smooth_;
            modCur_ += (modTarget_ - modCur_) * smooth_;
            if (bendTarget_ == 0.0f && std::fabs(bendCur_) < 1e-4f) bendCur_ = 0.0f;
            if (modTarget_ == 0.0f && modCur_ < 1e-4f) modCur_ = 0.0f;
            float pitchFactor = 1.0f;
            if (bendCur_ != 0.0f || modCur_ != 0.0f) {
                lfoPhase_ += kVibratoHz / static_cast<float>(sampleRate_);
                if (lfoPhase_ >= 1.0f) lfoPhase_ -= 1.0f;
                const float semis = bendCur_ + modCur_ * kVibratoSemitones * std::sin(2.0f * std::numbers::pi_v<float> * lfoPhase_);
                pitchFactor = std::exp2(semis / 12.0f);
            }

            float frameSum = 0.0f;
            for (auto& voice : voices_) {
                if (!voice.active) continue;

                const float envVal = voice.env.process();
                if (!voice.env.isActive()) {
                    voice.active = false;
                    continue;
                }

                const float oscSample = evalWaveform(waveform_, voice.phase);
                voice.phase += voice.phaseDelta * pitchFactor;
                if (voice.phase >= 1.0f)
                    voice.phase -= std::floor(voice.phase);

                frameSum += oscSample * envVal * voice.velocityGain;
            }

            outMono[frame] = frameSum * masterGain_;
        }

        // Dispatch any remaining events clamped to end of block
        while (nextEventIdx < totalEvents) {
            handleMidiEvent(events[nextEventIdx]);
            ++nextEventIdx;
        }
    }

private:
    [[nodiscard]] SynthVoice& allocateVoice() noexcept {
        // 1. Prefer an inactive voice
        for (auto& v : voices_) {
            if (!v.active) return v;
        }

        // 2. Otherwise steal the voice in Release with lowest envelope level
        SynthVoice* bestRelease = nullptr;
        float lowestReleaseLevel = 2.0f;
        for (auto& v : voices_) {
            if (v.env.stage() == AdsrEnvelope::Stage::Release && v.env.level() < lowestReleaseLevel) {
                lowestReleaseLevel = v.env.level();
                bestRelease = &v;
            }
        }
        if (bestRelease != nullptr) return *bestRelease;

        // 3. Fallback: steal oldest active voice
        SynthVoice* oldest = &voices_[0];
        for (auto& v : voices_) {
            if (v.age < oldest->age) oldest = &v;
        }
        return *oldest;
    }

    [[nodiscard]] static float evalWaveform(SynthWaveform wf, float phase) noexcept {
        switch (wf) {
            case SynthWaveform::Sine:
                return std::sin(2.0f * std::numbers::pi_v<float> * phase);
            case SynthWaveform::Sawtooth:
                return 2.0f * phase - 1.0f;
            case SynthWaveform::Square:
                return (phase < 0.5f) ? 1.0f : -1.0f;
            case SynthWaveform::Triangle:
                return 4.0f * std::fabs(phase - 0.5f) - 1.0f;
        }
        return 0.0f;
    }

    double sampleRate_{48000.0};
    float attackSec_{0.01f};
    float decaySec_{0.1f};
    float sustain_{0.7f};
    float releaseSec_{0.2f};
    float masterGain_{0.25f};
    static constexpr float kBendSemitones = 2.0f;
    static constexpr float kVibratoSemitones = 0.5f;
    static constexpr float kVibratoHz = 5.5f;
    bool sustainDown_{false};
    float bendTarget_{0.0f}, bendCur_{0.0f};   // semitones
    float modTarget_{0.0f}, modCur_{0.0f};     // 0..1
    float lfoPhase_{0.0f};
    float smooth_{0.004f};

    SynthWaveform waveform_{SynthWaveform::Sawtooth};
    std::array<SynthVoice, MaxVoices> voices_{};
    std::uint64_t ageCounter_{0};
};

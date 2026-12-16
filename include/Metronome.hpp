#pragma once

#include "Transport.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>

class Metronome {
public:
    Metronome() = default;

    void prepare(double sampleRate) noexcept {
        sampleRate_ = (sampleRate > 0.0) ? sampleRate : 48000.0;
        reset();
    }

    void reset() noexcept {
        active_ = false;
        phase_ = 0.0;
        phaseDelta_ = 0.0;
        envLevel_ = 0.0f;
        envStep_ = 0.0f;
    }

    void setEnabled(bool enabled) noexcept {
        enabled_.store(enabled, std::memory_order_release);
    }

    [[nodiscard]] bool isEnabled() const noexcept {
        return enabled_.load(std::memory_order_acquire);
    }

    void setGain(float gain) noexcept {
        gain_.store(std::clamp(gain, 0.0f, 1.0f), std::memory_order_release);
    }

    [[nodiscard]] float gain() const noexcept {
        return gain_.load(std::memory_order_acquire);
    }

    void setFrequencies(float accentHz, float normalHz) noexcept {
        if (std::isfinite(accentHz))
            accentHz_.store(std::max(20.0f, accentHz), std::memory_order_release);

        if (std::isfinite(normalHz))
            normalHz_.store(std::max(20.0f, normalHz), std::memory_order_release);

    }

    void setClickDurationSec(float seconds) noexcept {
        if (!std::isfinite(seconds)) return;
        clickDurationSec_.store(std::clamp(seconds, 0.002f, 0.25f), std::memory_order_release);
    }

    // Triggers a click immediately at the current audio sample position.
    void triggerClick(bool accented) noexcept {
        const float freq = accented
            ? accentHz_.load(std::memory_order_acquire)
            : normalHz_.load(std::memory_order_acquire);
        const float gain = gain_.load(std::memory_order_acquire);
        const float duration = clickDurationSec_.load(std::memory_order_acquire);
        const std::size_t clickSamples = std::max<std::size_t>(
            1, static_cast<std::size_t>(duration * sampleRate_)
        );

        active_ = true;
        phase_ = 0.0;
        phaseDelta_ = static_cast<double>(freq) / sampleRate_;
        envLevel_ = gain * (accented ? 1.0f : 0.7f);
        envStep_ = envLevel_ / static_cast<float>(clickSamples);
    }

    // Renders mono click audio into `outMono` for `numFrames` synced to `transport`.
    // Zero heap allocations and zero locks.
    void renderBlock(
        std::span<float> outMono,
        const Transport& transport,
        std::size_t blockStartFrame,
        std::size_t numFrames
    ) noexcept {
        const std::size_t count = std::min(numFrames, outMono.size());
        if (count == 0) return;

        std::fill_n(outMono.begin(), count, 0.0f);

        if (!isEnabled() || !transport.isPlaying() || sampleRate_ <= 0.0) return;

        const double startBeat = transport.framesToBeats(blockStartFrame, sampleRate_);
        const double endBeat = transport.framesToBeats(blockStartFrame + count, sampleRate_);

        // First integer beat index >= startBeat
        const long long firstBeatIdx = (startBeat <= 0.0)
            ? 0LL
            : static_cast<long long>(std::ceil(startBeat - 1e-12));
        const long long lastBeatIdx = (endBeat <= 0.0)
            ? -1LL
            : static_cast<long long>(std::floor(endBeat - 1e-12));

        const double bpb = std::max(0.25, transport.beatsPerBar());

        // Collect up to 16 beat triggers within a single audio block
        struct ClickTrigger {
            std::size_t offset{0};
            bool accented{false};
        };
        ClickTrigger triggers[16]{};
        std::size_t triggerCount = 0;

        if (firstBeatIdx <= lastBeatIdx) {
            for (long long beatIdx = firstBeatIdx; beatIdx <= lastBeatIdx && triggerCount < 16; ++beatIdx) {
                const double beatPos = static_cast<double>(beatIdx);
                const std::size_t clickFrame = transport.beatsToFrames(beatPos, sampleRate_);
                const std::size_t offset = (clickFrame > blockStartFrame)
                    ? std::min(clickFrame - blockStartFrame, count - 1)
                    : 0;

                const double modBar = std::fmod(beatPos, bpb);
                const bool isAccent = (std::fabs(modBar) < 1e-6) || (std::fabs(modBar - bpb) < 1e-6);

                triggers[triggerCount++] = ClickTrigger{
                    .offset = offset,
                    .accented = isAccent
                };
            }
        }

        std::size_t nextTrig = 0;
        for (std::size_t frame = 0; frame < count; ++frame) {
            while (nextTrig < triggerCount && triggers[nextTrig].offset <= frame) {
                triggerClick(triggers[nextTrig].accented);
                ++nextTrig;
            }

            if (active_) {
                const float sample = static_cast<float>(
                    std::sin(2.0 * std::numbers::pi * phase_)
                ) * envLevel_;
                outMono[frame] = sample;

                phase_ += phaseDelta_;
                if (phase_ >= 1.0) phase_ -= std::floor(phase_);

                envLevel_ -= envStep_;
                if (envLevel_ <= 0.0f) {
                    envLevel_ = 0.0f;
                    active_ = false;
                }
            }
        }
    }

private:
    double sampleRate_{48000.0};
    std::atomic<float> accentHz_{1760.0f};
    std::atomic<float> normalHz_{880.0f};
    std::atomic<float> clickDurationSec_{0.025f};

    std::atomic<bool> enabled_{true};
    std::atomic<float> gain_{0.35f};

    bool active_{false};
    double phase_{0.0};
    double phaseDelta_{0.0};
    float envLevel_{0.0f};
    float envStep_{0.0f};
};

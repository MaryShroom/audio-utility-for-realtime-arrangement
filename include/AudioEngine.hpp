#pragma once

#include "AlsaOutput.hpp"
#include "Mixer.hpp"
#include "Transport.hpp"
#include "ui/UiSnapshot.hpp"

#include <alsa/asoundlib.h>
#include <atomic>
#include <cstddef>
#include <span>
#include <thread>
#include <mutex>
#include <cstdint>

// Real-time callback signature: no heap allocations, locks, exceptions, or blocking calls.
using AudioProcessFn = void (*)(void* userData, float* interleavedSamples, snd_pcm_uframes_t frames) noexcept;

// How the audio thread is doing, for the UI thread to print. Read with takeTimingStats().
struct AudioTimingStats {
    std::uint64_t maxCallbackUs{0};   // the longest callback since the last take
    std::uint64_t lateBlocks{0};      // callbacks that took longer than one period
};

class AudioEngine {
public:
    AudioEngine(const AudioConfig& config, snd_pcm_uframes_t periodFrames = 512);
    ~AudioEngine() noexcept;

    // Disable copying
    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    // Disable moving (owns std::thread and std::mutex)
    AudioEngine(AudioEngine&&) = delete;
    AudioEngine& operator=(AudioEngine&&) = delete;

    // Stops the engine first if it is running (start() it again afterwards).
    void setCallback(AudioProcessFn fn, void* userData = nullptr);
    void start();
    void stop();

    void setTransport(const Transport* transport) noexcept;
    [[nodiscard]] const Transport* transport() const noexcept;

    void setMixer(Mixer* mixer) noexcept;
    [[nodiscard]] const Mixer* mixer() const noexcept;

    void setMasterGain(float gain) noexcept;
    float masterGain() const noexcept;
    // The master fader's value itself, for the mixer: the master automation lane writes it (see Mixer::attachMasterGain).
    [[nodiscard]] std::atomic<float>* masterGainAtomic() noexcept { return &masterGain_; }

    void setMuted(bool muted) noexcept;
    bool isMuted() const noexcept;

    bool isRunning() const noexcept { return running_.load(std::memory_order_acquire); }
    int lastError() const noexcept { return lastError_.load(std::memory_order_acquire); }
    void clearLastError() noexcept { lastError_.store(0, std::memory_order_release); }

    unsigned int sampleRate() const noexcept { return output_.sampleRate(); }
    unsigned int channels() const noexcept { return output_.channels(); }
    snd_pcm_uframes_t periodFrames() const noexcept { return periodFrames_; }
    snd_pcm_uframes_t bufferFrames() const noexcept { return output_.bufferFrames(); }   // frames queued to the device at most
    [[nodiscard]] AlsaRtStats rtStats() const noexcept { return output_.rtStats(); }

    // Returns and resets the timing numbers (UI thread). The audio thread only does relaxed atomic updates.
    [[nodiscard]] AudioTimingStats takeTimingStats() noexcept;

    // Called from non-RT / UI thread to gather a snapshot without blocking RT.
    [[nodiscard]] aura::ui::UiSnapshot buildUiSnapshot() const noexcept;

private:
    void stopLocked();
    void audioThreadLoop();
    // Asks for a real-time priority for the calling (audio) thread and says what it got on stderr.
    void trySetRealtimePriority() noexcept;
    void applyMasterStage(std::span<float> interleavedSamples, float& smoothedGain) const noexcept;

    AlsaOutput output_;
    snd_pcm_uframes_t periodFrames_ = 512;

    std::atomic<AudioProcessFn> callbackFn_{nullptr};
    std::atomic<void*> callbackCtx_{nullptr};

    std::mutex controlMutex_;
    std::atomic<bool> running_{false};
    std::atomic<bool> muted_{false};
    std::atomic<int> lastError_{0};
    std::atomic<float> masterGain_{0.8f};
    std::thread audioThread_;

    std::atomic<std::uint64_t> maxCallbackUs_{0};
    std::atomic<std::uint64_t> lateBlocks_{0};

    std::atomic<float> masterPeakLeft_{0.0f};
    std::atomic<float> masterPeakRight_{0.0f};

    std::atomic<const Transport*> transport_{nullptr};
    std::atomic<const Mixer*> mixer_{nullptr};
    std::atomic<Mixer*> mutableMixer_{nullptr};
};

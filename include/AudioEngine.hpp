#pragma once

#include "AlsaOutput.hpp"

#include <alsa/asoundlib.h>
#include <atomic>
#include <cstddef>
#include <functional>
#include <span>
#include <thread>
#include <mutex>

// Callback receives an interleaved sample span and the frame count to fill.
// Keep this real-time safe: no heap allocations or locks inside the callback.
using AudioProcessCallback =
    std::function<void(std::span<float> interleavedSamples, snd_pcm_uframes_t frames)>;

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

    void setCallback(AudioProcessCallback callback);
    void start();
    void stop();

    void setMasterGain(float gain) noexcept;
    float masterGain() const noexcept;

    void setMuted(bool muted) noexcept;
    bool isMuted() const noexcept;

    bool isRunning() const noexcept { return running_.load(std::memory_order_acquire); }
    int lastError() const noexcept { return lastError_.load(std::memory_order_acquire); }
    void clearLastError() noexcept { lastError_.store(0, std::memory_order_release); }

    unsigned int sampleRate() const noexcept { return output_.sampleRate(); }
    unsigned int channels() const noexcept { return output_.channels(); }
    snd_pcm_uframes_t periodFrames() const noexcept { return periodFrames_; }

private:
    void stopLocked();
    void audioThreadLoop();
    void applyMasterStage(std::span<float> interleavedSamples, float& smoothedGain) const noexcept;


    AlsaOutput output_;
    snd_pcm_uframes_t periodFrames_ = 512;
    AudioProcessCallback callback_;

    std::mutex controlMutex_;
    std::atomic<bool> running_{false};
    std::atomic<bool> muted_{false};
    std::atomic<int> lastError_{0};
    std::atomic<float> masterGain_{0.8f};
    std::thread audioThread_;
};

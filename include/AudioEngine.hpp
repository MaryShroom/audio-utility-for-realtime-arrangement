#pragma once

#include "AlsaOutput.hpp"

#include <alsa/asoundlib.h>
#include <atomic>
#include <cstddef>
#include <functional>
#include <span>
#include <thread>

// Callback receives an interleaved sample span and the frame count to fill.
// Keep this real-time safe: no heap allocations or locks inside the callback.
using AudioProcessCallback =
    std::function<void(std::span<float> interleavedSamples, snd_pcm_uframes_t frames)>;

class AudioEngine {
public:
    AudioEngine(const AudioConfig& config, snd_pcm_uframes_t periodFrames = 512);
    ~AudioEngine();

    // Disable copying
    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    // Allow moving ownership
    AudioEngine(AudioEngine&&) = delete;
    AudioEngine& operator=(AudioEngine&&) = delete;

    void setCallback(AudioProcessCallback callback);
    void start();
    void stop();

    bool isRunning() const noexcept { return running_.load(std::memory_order_acquire); }
    unsigned int sampleRate() const noexcept { return output_.sampleRate(); }
    unsigned int channels() const noexcept { return output_.channels(); }
    snd_pcm_uframes_t periodFrames() const noexcept { return periodFrames_; }

private:
    void audioThreadLoop();

    AlsaOutput output_;
    snd_pcm_uframes_t periodFrames_ = 512;
    AudioProcessCallback callback_;

    std::atomic<bool> running_{false};
    std::thread audioThread_;
};

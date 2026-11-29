#include "AudioEngine.hpp"

#include <cerrno>
#include <iostream>
#include <utility>
#include <vector>
#include <algorithm>

AudioEngine::AudioEngine(const AudioConfig& config, snd_pcm_uframes_t periodFrames)
    : output_(config), periodFrames_(periodFrames) {}

AudioEngine::~AudioEngine() {
    stop();
}

void AudioEngine::setCallback(AudioProcessCallback callback) {
    std::lock_guard<std::mutex> lock(controlMutex_);
    if (running_.load(std::memory_order_acquire) || audioThread_.joinable()) stopLocked();
    callback_ = std::move(callback);
}

void AudioEngine::start() {
    std::lock_guard<std::mutex> lock(controlMutex_);
    if (running_.load(std::memory_order_acquire)) return; // Already running
    if (audioThread_.joinable()) audioThread_.join(); // Cleanup thread if audioThreadLoop exited early on error
    running_.store(true, std::memory_order_release);
    audioThread_ = std::thread(&AudioEngine::audioThreadLoop, this);
}

void AudioEngine::stop() {
    std::lock_guard<std::mutex> lock(controlMutex_);
    stopLocked();
}

void AudioEngine::stopLocked() {
    running_.store(false, std::memory_order_release);
    if (audioThread_.joinable()) audioThread_.join();
}

void AudioEngine::audioThreadLoop() {
    const unsigned int numChannels = output_.channels();
    // Pre-allocated outside the real-time write loop to avoid heap allocations
    std::vector<float> interleavedBuffer(static_cast<std::size_t>(periodFrames_) * numChannels, 0.0f);

    // Audio synthesis & playback loop strictly lock-free
    while (running_.load(std::memory_order_acquire)) {
        std::span<float> bufferSpan(interleavedBuffer);

        if (callback_) {
            callback_(bufferSpan, periodFrames_);
        } else {
            std::fill(bufferSpan.begin(), bufferSpan.end(), 0.0f);
        }

        snd_pcm_sframes_t written = 0;
        while (written < static_cast<snd_pcm_sframes_t>(periodFrames_) && running_.load(std::memory_order_acquire)) {
            const auto remaining = static_cast<snd_pcm_uframes_t>(static_cast<snd_pcm_sframes_t>(periodFrames_) - written);
            const std::size_t offset = static_cast<std::size_t>(written) * numChannels;
            std::span<const float> slice(interleavedBuffer.data() + offset, static_cast<std::size_t>(remaining) * numChannels);

            // Write audio frames to ALSA
            const snd_pcm_sframes_t result = output_.writeFrames(slice, remaining);
            if (result == -EPIPE) {
                // Buffer underrun occured. recover and keep going
                std::cerr << "ALSA underrun (-EPIPE), recovering...\n";
                const int recErr = output_.recoverUnderrun();
                if (recErr < 0) {
                    std::cerr << "ALSA prepare failed: " << snd_strerror(recErr) << "\n";
                    running_.store(false, std::memory_order_release);
                    break;
                }
            } else if (result == -ESTRPIPE) {
                // Device/hardware sleep occured. recover and keep going
                std::cerr << "ALSA stream suspended (-ESTRPIPE), recovering...\n";
                const int recErr = output_.recoverSuspended();
                if (recErr < 0) {
                    std::cerr << "ALSA resume/prepare failed: " << snd_strerror(recErr) << "\n";
                    running_.store(false, std::memory_order_release);
                    break;
                }
            } else if (result < 0) {
                std::cerr << "ALSA write error: " << snd_strerror(static_cast<int>(result)) << "\n";
                running_.store(false, std::memory_order_release);
                break;
            } else {
                written += result;
            }
        }
    }

    const int drainErr = output_.drain();
    if (drainErr < 0) std::cerr << "ALSA drain warning: " << snd_strerror(drainErr) << "\n";
}

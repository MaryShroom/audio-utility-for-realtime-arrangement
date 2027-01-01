#pragma once

// ALSA capture device, independent of the playback AudioEngine.

#include <alsa/asoundlib.h>

#include <cstddef>
#include <span>
#include <string>

struct CaptureConfig {
    std::string deviceName{"default"};
    unsigned int sampleRate{48000};
    unsigned int channels{2};
    unsigned int latencyUs{50000};
};

class AudioCapture {
public:
    AudioCapture(const CaptureConfig& config, snd_pcm_uframes_t periodFrames = 512);
    ~AudioCapture();

    AudioCapture(const AudioCapture&) = delete;
    AudioCapture& operator=(const AudioCapture&) = delete;

    bool open();
    void close() noexcept;

    // Reads up to `frames` interleaved float samples into `outInterleaved`.
    // Returns number of frames read (0 on overrun recovery or closed stream).
    std::size_t readFrames(std::span<float> outInterleaved, snd_pcm_uframes_t frames) noexcept;

    [[nodiscard]] bool isOpen() const noexcept { return pcm_ != nullptr; }
    [[nodiscard]] unsigned int sampleRate() const noexcept { return sampleRate_; }
    [[nodiscard]] unsigned int channels() const noexcept { return channels_; }
    [[nodiscard]] snd_pcm_uframes_t periodFrames() const noexcept { return periodFrames_; }
    [[nodiscard]] int lastError() const noexcept { return lastError_; }

private:
    CaptureConfig config_;
    snd_pcm_t* pcm_{nullptr};
    snd_pcm_uframes_t periodFrames_{512};
    unsigned int sampleRate_{48000};
    unsigned int channels_{2};
    int lastError_{0};
};

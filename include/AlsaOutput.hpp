#pragma once

#include <alsa/asoundlib.h>

#include <cstddef>
#include <span>
#include <string>

struct AudioConfig {
    std::string deviceName = "default";
    unsigned int sampleRate = 48000;
    unsigned int channels = 2; // 1 for mono, 2 for stereo
    unsigned int latencyUs = 50000; // Overall latency in microseconds, 50000 microseconds = 50 milliseconds
};

class AlsaOutput {
public:
    explicit AlsaOutput(const AudioConfig& config);
    ~AlsaOutput() noexcept;

    // Disable copying
    AlsaOutput(const AlsaOutput&) = delete;
    AlsaOutput& operator=(const AlsaOutput&) = delete;

    // Allow moving ownership
    AlsaOutput(AlsaOutput&& other) noexcept;
    AlsaOutput& operator=(AlsaOutput&& other) noexcept;

    unsigned int sampleRate() const noexcept { return actualSampleRate_; }
    unsigned int channels() const noexcept { return channels_; }

    snd_pcm_sframes_t writeFrames(std::span<const float> interleavedSamples, snd_pcm_uframes_t frames);
    int recoverUnderrun();
    int recoverSuspended();
    int drain();

private:
    snd_pcm_t* handle_ = nullptr;
    unsigned int actualSampleRate_ = 48000;
    unsigned int channels_ = 2;
};

#pragma once

// ALSA playback device. The audio thread writes and recovers; rtStats() may be read from any thread.

#include <alsa/asoundlib.h>

#include <cstddef>
#include <span>
#include <string>
#include <atomic>
#include <cstdint>

struct AudioConfig {
    std::string deviceName = "default";
    unsigned int sampleRate = 48000;
    unsigned int channels = 2; // 1 for mono, 2 for stereo
    unsigned int latencyUs = 50000; // Fallback target latency in microseconds if periodFrames == 0
    snd_pcm_uframes_t periodFrames = 512;
    unsigned int periods = 2;
    bool allowResample = false;
};

struct AlsaRtStats {
    std::uint64_t xruns{0};
    std::uint64_t suspends{0};
    std::uint64_t resumeInProgress{0};
    std::uint64_t zeroFrameWrites{0};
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
    snd_pcm_uframes_t periodFrames() const noexcept { return actualPeriodFrames_; }
    snd_pcm_uframes_t bufferFrames() const noexcept { return actualBufferFrames_; }   // what the device really gave us

    snd_pcm_sframes_t writeFrames(std::span<const float> interleavedSamples, snd_pcm_uframes_t frames);
    int recoverUnderrun() noexcept;
    int recoverSuspended() noexcept;
    int drain() noexcept;

    // Gets the device ready to be written to. Needed after drain() (which leaves it stopped), so
    // an engine that was stopped can play again. Harmless on a device that is already ready.
    int prepare() noexcept;

    void recordZeroFrameWrite() noexcept { zeroFrameWrites_.fetch_add(1, std::memory_order_relaxed); }
    AlsaRtStats rtStats() const noexcept;

private:
    snd_pcm_t* handle_ = nullptr;
    unsigned int actualSampleRate_ = 48000;
    unsigned int channels_ = 2;
    snd_pcm_uframes_t actualPeriodFrames_ = 512;
    snd_pcm_uframes_t actualBufferFrames_ = 0;

    std::atomic<std::uint64_t> xrunCount_{0};
    std::atomic<std::uint64_t> suspendCount_{0};
    std::atomic<std::uint64_t> resumeInProgressCount_{0};
    std::atomic<std::uint64_t> zeroFrameWrites_{0};
};

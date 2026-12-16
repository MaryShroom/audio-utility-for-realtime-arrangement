#include "AlsaOutput.hpp"

#include <cerrno>
#include <stdexcept>
#include <utility>
#include <string>

AlsaOutput::AlsaOutput(const AudioConfig& config)
    : actualSampleRate_(config.sampleRate), channels_(config.channels) {
    int err = snd_pcm_open(&handle_, config.deviceName.c_str(), SND_PCM_STREAM_PLAYBACK, 0);
    if (err < 0) {
        throw std::runtime_error(std::string("Failed to open ALSA device: ") + snd_strerror(err));
    }

    // Configure hardware/software parameters
    err = snd_pcm_set_params(
        handle_,
        SND_PCM_FORMAT_FLOAT_LE,
        SND_PCM_ACCESS_RW_INTERLEAVED,
        channels_,
        actualSampleRate_,
        1, // 1 for true for allowing ALSA to resampling
        config.latencyUs
    );
    if (err < 0) {
        snd_pcm_close(handle_);
        handle_ = nullptr;
        throw std::runtime_error(std::string("Failed to set ALSA params: ") + snd_strerror(err));
    }

    snd_pcm_hw_params_t* currentParams = nullptr;
    snd_pcm_hw_params_alloca(&currentParams);
    if (snd_pcm_hw_params_current(handle_, currentParams) == 0) {
        unsigned int negotiatedRate = actualSampleRate_;
        unsigned int negotiatedChannels = channels_;
        if (snd_pcm_hw_params_get_rate(currentParams, &negotiatedRate, nullptr) == 0 && negotiatedRate > 0) {
            actualSampleRate_ = negotiatedRate;
        }
        if (snd_pcm_hw_params_get_channels(currentParams, &negotiatedChannels) == 0 && negotiatedChannels > 0) {
            channels_ = negotiatedChannels;
        }
    }

}

AlsaOutput::~AlsaOutput() noexcept {
    if (handle_ != nullptr) {
        snd_pcm_close(handle_);
        handle_ = nullptr;
    }
}

AlsaOutput::AlsaOutput(AlsaOutput&& other) noexcept
    : handle_(std::exchange(other.handle_, nullptr)),
      actualSampleRate_(other.actualSampleRate_),
      channels_(other.channels_) {}

AlsaOutput& AlsaOutput::operator=(AlsaOutput&& other) noexcept {
    if (this != &other) {
        if (handle_ != nullptr) snd_pcm_close(handle_);

        handle_ = std::exchange(other.handle_, nullptr);
        actualSampleRate_ = other.actualSampleRate_;
        channels_ = other.channels_;
    }
    return *this;
}

snd_pcm_sframes_t AlsaOutput::writeFrames(std::span<const float> interleavedSamples, snd_pcm_uframes_t frames) {
    if (handle_ == nullptr) return -ENODEV;

    const std::size_t requiredSamples = static_cast<std::size_t>(frames) * channels_;

    if (interleavedSamples.size() < requiredSamples) return -EINVAL;

    return snd_pcm_writei(handle_, interleavedSamples.data(), frames);
}

int AlsaOutput::recoverUnderrun() {
    if (handle_ == nullptr) return -ENODEV;
    return snd_pcm_prepare(handle_);
}

int AlsaOutput::recoverSuspended() {
    if (handle_ == nullptr) return -ENODEV;

    int err = snd_pcm_resume(handle_);
    if (err == -EAGAIN) {
        // Driver is still waking up, wait few moments and retry once
        snd_pcm_wait(handle_, 100);
        err = snd_pcm_resume(handle_);
    }

    // Fallback for driver/hardware that don't support snd_pcm_resume (-ENOSYS)
    if (err < 0) err = snd_pcm_prepare(handle_);

    return err;
}

int AlsaOutput::prepare() {
    if (handle_ == nullptr) return -ENODEV;
    return snd_pcm_prepare(handle_);
}

int AlsaOutput::drain() {
    if (handle_ == nullptr) return -ENODEV;
    return snd_pcm_drain(handle_);
}

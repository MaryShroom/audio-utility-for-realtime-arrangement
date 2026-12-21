#include "AlsaOutput.hpp"

#include <cerrno>
#include <iostream>
#include <stdexcept>
#include <utility>
#include <string>


namespace {

void configureHardwareAndSoftware(snd_pcm_t* handle, const AudioConfig& config,
                                   unsigned int& ioRate, unsigned int& ioChannels,
                                   snd_pcm_uframes_t& ioPeriodFrames,
                                   snd_pcm_uframes_t& outBufferFrames, unsigned int& outPeriods) {
    snd_pcm_hw_params_t* hw = nullptr;
    snd_pcm_hw_params_alloca(&hw);
    int err = snd_pcm_hw_params_any(handle, hw);
    if (err < 0) {
        throw std::runtime_error(std::string("snd_pcm_hw_params_any failed: ") + snd_strerror(err));
    }

    const int resampleFlag = config.allowResample ? 1 : 0;
    if ((err = snd_pcm_hw_params_set_rate_resample(handle, hw, resampleFlag)) < 0) {
        throw std::runtime_error(std::string("snd_pcm_hw_params_set_rate_resample failed: ") + snd_strerror(err));
    }
    if ((err = snd_pcm_hw_params_set_access(handle, hw, SND_PCM_ACCESS_RW_INTERLEAVED)) < 0) {
        throw std::runtime_error(std::string("snd_pcm_hw_params_set_access failed: ") + snd_strerror(err));
    }
    if ((err = snd_pcm_hw_params_set_format(handle, hw, SND_PCM_FORMAT_FLOAT_LE)) < 0) {
        throw std::runtime_error(std::string("snd_pcm_hw_params_set_format failed: ") + snd_strerror(err));
    }
    if ((err = snd_pcm_hw_params_set_channels_near(handle, hw, &ioChannels)) < 0 || ioChannels == 0) {
        throw std::runtime_error(std::string("snd_pcm_hw_params_set_channels_near failed: ") + snd_strerror(err));
    }

    int dir = 0;
    if ((err = snd_pcm_hw_params_set_rate_near(handle, hw, &ioRate, &dir)) < 0 || ioRate == 0) {
        throw std::runtime_error(std::string("snd_pcm_hw_params_set_rate_near failed: ") + snd_strerror(err));
    }

    snd_pcm_uframes_t targetPeriod = config.periodFrames;
    if (targetPeriod == 0) {
        const unsigned long long framesFromLatency =
            (static_cast<unsigned long long>(ioRate) * config.latencyUs) / 2000000ULL;
        targetPeriod = framesFromLatency > 0 ? static_cast<snd_pcm_uframes_t>(framesFromLatency) : 512;
    }

    dir = 0;
    if ((err = snd_pcm_hw_params_set_period_size_near(handle, hw, &targetPeriod, &dir)) < 0 || targetPeriod == 0) {
        throw std::runtime_error(std::string("snd_pcm_hw_params_set_period_size_near failed: ") + snd_strerror(err));
    }

    unsigned int periods = config.periods > 0 ? config.periods : 2;
    dir = 0;
    (void)snd_pcm_hw_params_set_periods_near(handle, hw, &periods, &dir);

    if ((err = snd_pcm_hw_params(handle, hw)) < 0) {
        throw std::runtime_error(std::string("snd_pcm_hw_params failed: ") + snd_strerror(err));
    }

    snd_pcm_uframes_t gotPeriod = 0;
    dir = 0;
    if (snd_pcm_hw_params_get_period_size(hw, &gotPeriod, &dir) == 0 && gotPeriod > 0) {
        ioPeriodFrames = gotPeriod;
    } else {
        ioPeriodFrames = targetPeriod;
    }

    // What the device actually gave us (the request above is only a wish).
    outBufferFrames = 0;
    (void)snd_pcm_hw_params_get_buffer_size(hw, &outBufferFrames);
    outPeriods = 0;
    dir = 0;
    (void)snd_pcm_hw_params_get_periods(hw, &outPeriods, &dir);

    snd_pcm_sw_params_t* sw = nullptr;
    snd_pcm_sw_params_alloca(&sw);
    if ((err = snd_pcm_sw_params_current(handle, sw)) < 0) {
        throw std::runtime_error(std::string("snd_pcm_sw_params_current failed: ") + snd_strerror(err));
    }
    // Start playback once at least one full period is queued; wake when one period is available.
    (void)snd_pcm_sw_params_set_start_threshold(handle, sw, ioPeriodFrames);
    (void)snd_pcm_sw_params_set_avail_min(handle, sw, ioPeriodFrames);
    if ((err = snd_pcm_sw_params(handle, sw)) < 0) {
        throw std::runtime_error(std::string("snd_pcm_sw_params failed: ") + snd_strerror(err));
    }
}

} // namespace

AlsaOutput::AlsaOutput(const AudioConfig& config)
    : actualSampleRate_(config.sampleRate),
      channels_(config.channels),
      actualPeriodFrames_(config.periodFrames)
{
    const int err = snd_pcm_open(&handle_, config.deviceName.c_str(), SND_PCM_STREAM_PLAYBACK, 0);
    if (err < 0) {
        throw std::runtime_error(std::string("Failed to open ALSA device: ") + snd_strerror(err));
    }

    try {
        unsigned int periods = 0;
        configureHardwareAndSoftware(handle_, config, actualSampleRate_, channels_, actualPeriodFrames_,
                                     actualBufferFrames_, periods);
        // One line to compare machines: the same request can come back different on another sound server.
        std::cerr << "ALSA device \"" << config.deviceName << "\": " << actualSampleRate_ << " Hz, "
                  << channels_ << " ch, period " << actualPeriodFrames_ << " frames, buffer "
                  << actualBufferFrames_ << " frames (" << periods << " periods)\n";
    } catch (...) {
        snd_pcm_close(handle_);
        handle_ = nullptr;
        throw;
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
      channels_(other.channels_),
      actualPeriodFrames_(other.actualPeriodFrames_),
      actualBufferFrames_(other.actualBufferFrames_),
      xrunCount_(other.xrunCount_.load(std::memory_order_relaxed)),
      suspendCount_(other.suspendCount_.load(std::memory_order_relaxed)),
      resumeInProgressCount_(other.resumeInProgressCount_.load(std::memory_order_relaxed)),
      zeroFrameWrites_(other.zeroFrameWrites_.load(std::memory_order_relaxed)) {}

AlsaOutput& AlsaOutput::operator=(AlsaOutput&& other) noexcept {
    if (this != &other) {
        if (handle_ != nullptr) snd_pcm_close(handle_);

        handle_ = std::exchange(other.handle_, nullptr);
        actualSampleRate_ = other.actualSampleRate_;
        channels_ = other.channels_;
        actualPeriodFrames_ = other.actualPeriodFrames_;
        actualBufferFrames_ = other.actualBufferFrames_;
        xrunCount_.store(other.xrunCount_.load(std::memory_order_relaxed), std::memory_order_relaxed);
        suspendCount_.store(other.suspendCount_.load(std::memory_order_relaxed), std::memory_order_relaxed);
        resumeInProgressCount_.store(other.resumeInProgressCount_.load(std::memory_order_relaxed), std::memory_order_relaxed);
        zeroFrameWrites_.store(other.zeroFrameWrites_.load(std::memory_order_relaxed), std::memory_order_relaxed);
    }
    return *this;
}

snd_pcm_sframes_t AlsaOutput::writeFrames(std::span<const float> interleavedSamples, snd_pcm_uframes_t frames) {
    if (handle_ == nullptr) return -ENODEV;

    const std::size_t requiredSamples = static_cast<std::size_t>(frames) * channels_;

    if (interleavedSamples.size() < requiredSamples) return -EINVAL;

    return snd_pcm_writei(handle_, interleavedSamples.data(), frames);
}

int AlsaOutput::recoverUnderrun() noexcept {
    if (handle_ == nullptr) return -ENODEV;
    xrunCount_.fetch_add(1, std::memory_order_relaxed);
    return snd_pcm_prepare(handle_);
}

int AlsaOutput::recoverSuspended() noexcept {
    if (handle_ == nullptr) return -ENODEV;
    suspendCount_.fetch_add(1, std::memory_order_relaxed);

    // Never call snd_pcm_wait on the RT thread; if resume is still in progress (-EAGAIN),
    // return early so the next period retries without stalling.
    const int err = snd_pcm_resume(handle_);
    if (err == -EAGAIN) {
        resumeInProgressCount_.fetch_add(1, std::memory_order_relaxed);
        return -EAGAIN;
    }

    if (err < 0) return snd_pcm_prepare(handle_);
    return 0;
}

int AlsaOutput::prepare() noexcept {
    if (handle_ == nullptr) return -ENODEV;
    return snd_pcm_prepare(handle_);
}

int AlsaOutput::drain() noexcept {
    if (handle_ == nullptr) return -ENODEV;
    return snd_pcm_drain(handle_);
}

AlsaRtStats AlsaOutput::rtStats() const noexcept {
    return AlsaRtStats{
        .xruns = xrunCount_.load(std::memory_order_acquire),
        .suspends = suspendCount_.load(std::memory_order_acquire),
        .resumeInProgress = resumeInProgressCount_.load(std::memory_order_acquire),
        .zeroFrameWrites = zeroFrameWrites_.load(std::memory_order_acquire),
    };
}

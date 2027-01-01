#include "AudioCapture.hpp"

#include <algorithm>
#include <stdexcept>
#include <cerrno>

AudioCapture::AudioCapture(const CaptureConfig& config, snd_pcm_uframes_t periodFrames)
    : config_(config),
      periodFrames_(periodFrames > 0 ? periodFrames : 512),
      sampleRate_(config.sampleRate),
      channels_(config.channels) {}

AudioCapture::~AudioCapture() {
    close();
}

bool AudioCapture::open() {
    close();

    int err = snd_pcm_open(&pcm_, config_.deviceName.c_str(), SND_PCM_STREAM_CAPTURE, 0);
    if (err < 0) {
        lastError_ = err;
        pcm_ = nullptr;
        return false;
    }

    snd_pcm_hw_params_t* hw = nullptr;
    snd_pcm_hw_params_alloca(&hw);
    snd_pcm_hw_params_any(pcm_, hw);

    err = snd_pcm_hw_params_set_access(pcm_, hw, SND_PCM_ACCESS_RW_INTERLEAVED);
    if (err < 0) { lastError_ = err; close(); return false; }

    err = snd_pcm_hw_params_set_format(pcm_, hw, SND_PCM_FORMAT_FLOAT_LE);
    if (err < 0) { lastError_ = err; close(); return false; }

    err = snd_pcm_hw_params_set_channels(pcm_, hw, config_.channels);
    if (err < 0) { lastError_ = err; close(); return false; }

    unsigned int rate = config_.sampleRate;
    err = snd_pcm_hw_params_set_rate_near(pcm_, hw, &rate, nullptr);
    if (err < 0) { lastError_ = err; close(); return false; }
    sampleRate_ = rate;

    unsigned int lat = config_.latencyUs;
    snd_pcm_hw_params_set_buffer_time_near(pcm_, hw, &lat, nullptr);

    snd_pcm_uframes_t pFrames = periodFrames_;
    err = snd_pcm_hw_params_set_period_size_near(pcm_, hw, &pFrames, nullptr);
    if (err < 0) { lastError_ = err; close(); return false; }
    periodFrames_ = pFrames;

    err = snd_pcm_hw_params(pcm_, hw);
    if (err < 0) { lastError_ = err; close(); return false; }

    err = snd_pcm_prepare(pcm_);
    if (err < 0) { lastError_ = err; close(); return false; }

    channels_ = config_.channels;
    lastError_ = 0;
    return true;
}

void AudioCapture::close() noexcept {
    if (pcm_ != nullptr) {
        snd_pcm_drop(pcm_);
        snd_pcm_close(pcm_);
        pcm_ = nullptr;
    }
}

std::size_t AudioCapture::readFrames(std::span<float> outInterleaved, snd_pcm_uframes_t frames) noexcept {
    if (pcm_ == nullptr || frames == 0 || channels_ == 0) return 0;

    const std::size_t maxFramesBySpan = outInterleaved.size() / static_cast<std::size_t>(channels_);
    const snd_pcm_uframes_t toRead = std::min<snd_pcm_uframes_t>(
        frames,
        static_cast<snd_pcm_uframes_t>(maxFramesBySpan)
    );
    if (toRead == 0) return 0;

    snd_pcm_sframes_t got = snd_pcm_readi(pcm_, outInterleaved.data(), toRead);
    if (got < 0) {
        lastError_ = static_cast<int>(got);
        if (got == -EPIPE) {
            // Buffer overrun: recover cleanly
            snd_pcm_prepare(pcm_);
        } else if (got == -ESTRPIPE) {
            // May block up to about 0.8 s: this runs on the recording thread, never the playback thread.
            constexpr int kMaxResumeRetries = 8;
            int resumeErr = -EAGAIN;
            for (int attempt = 0; attempt < kMaxResumeRetries; ++attempt) {
                resumeErr = snd_pcm_resume(pcm_);
                if (resumeErr != -EAGAIN) break;
                snd_pcm_wait(pcm_, 100);
            }
            if (resumeErr < 0) snd_pcm_prepare(pcm_);
        }
        return 0;
    }

    return static_cast<std::size_t>(got);
}

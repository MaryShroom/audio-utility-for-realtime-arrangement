#include "AudioEngine.hpp"

#include <pthread.h>
#include <sched.h>

#include <cerrno>
#include <chrono>
#include <cstring>
#include <iostream>
#include <thread>
#include <stdexcept>
#include <utility>
#include <vector>
#include <algorithm>
#include <cmath>

namespace {

constexpr float kMaxMasterGain = 2.0f;
constexpr float kLimiterThreshold = 0.9f;
constexpr float kMinGainDb = -120.0f;
constexpr int kMaxZeroFrameWritesPerPeriod = 16;
// How fast the master gain follows the fader or the mute button. The old fixed 0.05 per frame was
// 0.4 ms, which is a click on mute; this is a one-pole smoother with a 5 ms time constant.
constexpr double kMasterGainSmoothSeconds = 0.005;

inline float limitSample(float x) noexcept {
    // Pass low/moderate signals linearly; softly compress peaks above threshold
    const float absX = std::abs(x);
    if (absX <= kLimiterThreshold) {
        return x;
    }

    const float sign = (x >= 0.0f) ? 1.0f : -1.0f;
    const float excess = absX - kLimiterThreshold;
    const float headroom = 1.0f - kLimiterThreshold;
    const float compressed = kLimiterThreshold + headroom * std::tanh(excess / headroom);
    return std::clamp(sign * compressed, -1.0f, 1.0f);
}

[[nodiscard]] inline float linearGainToDb(float gain) noexcept {
    if (!std::isfinite(gain) || gain <= 0.0f) {
        return kMinGainDb;
    }
    return 20.0f * std::log10(gain);
}

int clampRtPriority(int policy, int desired) noexcept {
    const int lo = ::sched_get_priority_min(policy);
    const int hi = ::sched_get_priority_max(policy);
    if (lo < 0 || hi < 0 || lo > hi) return desired;

    return std::clamp(desired, lo, hi);
}

} // namespace

AudioEngine::AudioEngine(const AudioConfig& config, snd_pcm_uframes_t periodFrames)
    : output_(config), periodFrames_(periodFrames) {
    if (periodFrames_ == 0) throw std::invalid_argument("periodFrames must be greater than zero");
    if (output_.channels() == 0) throw std::invalid_argument("AudioConfig channels must be greater than zero");
}

AudioEngine::~AudioEngine() noexcept {
    try {
        stop();
    } catch (...) {
        // Never allow exceptions to escape a destructor
    }
}

void AudioEngine::setCallback(AudioProcessFn fn, void* userData) {
    // The function and its data are two values, and the audio thread reads both. Change them only
    // while that thread is not running, or it could pair the new function with the old data.
    std::lock_guard<std::mutex> lock(controlMutex_);
    if (running_.load(std::memory_order_acquire) || audioThread_.joinable()) stopLocked();
    callbackCtx_.store(userData, std::memory_order_release);
    callbackFn_.store(fn, std::memory_order_release);
}

void AudioEngine::start() {
    std::lock_guard<std::mutex> lock(controlMutex_);
    if (running_.load(std::memory_order_acquire)) return;
    if (audioThread_.joinable()) audioThread_.join();
    if (Mixer* m = mutableMixer_.load(std::memory_order_acquire); m != nullptr) {
        m->purgeRemovedTracks();
    }
    lastError_.store(0, std::memory_order_release);

    // The previous run ended with drain(), which leaves the device stopped (writing to it fails
    // with -EBADFD). Prepare it again, or a restarted engine dies on its first block.
    if (const int prepareErr = output_.prepare(); prepareErr < 0) {
        lastError_.store(prepareErr, std::memory_order_release);
        return;
    }

    // One period of silence first. The thread renders after the device asks for more, so on a short
    // buffer a late wake-up is an underrun; this gives the first real block a period of slack.
    // It costs one period (about 10 ms at 512 / 48 kHz) of latency.
    {
        const std::vector<float> silence(static_cast<std::size_t>(periodFrames_) * output_.channels(), 0.0f);
        const snd_pcm_sframes_t r = output_.writeFrames(silence, periodFrames_);
        if (r < 0) {
            lastError_.store(static_cast<int>(r), std::memory_order_release);
            return;
        }
    }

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
    if (Mixer* m = mutableMixer_.load(std::memory_order_acquire); m != nullptr) {
        m->purgeRemovedTracks();
    }
}

void AudioEngine::setTransport(const Transport* transport) noexcept {
    transport_.store(transport, std::memory_order_release);
}

const Transport* AudioEngine::transport() const noexcept {
    return transport_.load(std::memory_order_acquire);
}

void AudioEngine::setMixer(Mixer* mixer) noexcept {
    mutableMixer_.store(mixer, std::memory_order_release);
    mixer_.store(mixer, std::memory_order_release);
}

const Mixer* AudioEngine::mixer() const noexcept {
    return mixer_.load(std::memory_order_acquire);
}

void AudioEngine::setMasterGain(float gain) noexcept {
    const float clamped = std::clamp(gain, 0.0f, kMaxMasterGain);
    masterGain_.store(clamped, std::memory_order_release);
}

float AudioEngine::masterGain() const noexcept {
    return masterGain_.load(std::memory_order_acquire);
}

void AudioEngine::setMuted(bool muted) noexcept {
    muted_.store(muted, std::memory_order_release);
}

bool AudioEngine::isMuted() const noexcept {
    return muted_.load(std::memory_order_acquire);
}

AudioTimingStats AudioEngine::takeTimingStats() noexcept {
    return AudioTimingStats{
        .maxCallbackUs = maxCallbackUs_.exchange(0, std::memory_order_relaxed),
        .lateBlocks = lateBlocks_.exchange(0, std::memory_order_relaxed),
    };
}

aura::ui::UiSnapshot AudioEngine::buildUiSnapshot() const noexcept {
    aura::ui::UiSnapshot snap{};
    snap.sampleRate = sampleRate();

    snap.masterPeakLeft = masterPeakLeft_.load(std::memory_order_acquire);
    snap.masterPeakRight = masterPeakRight_.load(std::memory_order_acquire);

    if (const Transport* t = transport(); t != nullptr) {
        snap.bpm = t->bpm();
        snap.playing = t->isPlaying();
        snap.paused = (t->state() == TransportState::Paused);
        snap.beatsPerBar = std::max(1, static_cast<std::int32_t>(t->beatsPerBar()));
        snap.timeSigDenom = std::max(1, static_cast<std::int32_t>(t->timeSignatureDenominator()));
        snap.positionSeconds = t->positionSeconds(sampleRate());
        const MusicalPosition pos = t->positionAtFrames(
            t->positionFrames(),
            static_cast<double>(sampleRate())
        );
        snap.songPosBeats = pos.totalBeats;
        snap.barNumber = static_cast<std::int32_t>(pos.bar);
        snap.beatInBar = pos.beatInBar;
    }

    if (const Mixer* m = mixer(); m != nullptr) {
        const std::size_t count = std::min(m->trackCount(), aura::ui::kMaxSnapshotTracks);
        snap.trackCount = count;
        for (std::size_t i = 0; i < count; ++i) {
            const MixerTrack& track = m->trackAt(i);
            snap.tracks[i].peakLeft = track.peakLeft();
            snap.tracks[i].peakRight = track.peakRight();
            snap.tracks[i].gainDb = linearGainToDb(track.getGain());
            snap.tracks[i].muted = track.isMuted();
            snap.tracks[i].solo = track.isSolo();
        }
    }

    return snap;
}

void AudioEngine::trySetRealtimePriority() noexcept {
    const pthread_t self = ::pthread_self();
    sched_param param{};
    param.sched_priority = clampRtPriority(SCHED_FIFO, 80);
    int err = ::pthread_setschedparam(self, SCHED_FIFO, &param);
    if (err == 0) {
        std::cerr << "Audio thread: SCHED_FIFO priority " << param.sched_priority << '\n';
        return;
    }
    param.sched_priority = clampRtPriority(SCHED_RR, 50);
    err = ::pthread_setschedparam(self, SCHED_RR, &param);
    if (err == 0) {
        std::cerr << "Audio thread: SCHED_RR priority " << param.sched_priority << '\n';
        return;
    }
    // Usually the user has no real-time limit (rtprio in limits.conf, or rtkit): not an error,
    // but the audio may glitch when the machine is busy.
    std::cerr << "Audio thread: no real-time priority (" << std::strerror(err) << ")\n";
}

void AudioEngine::applyMasterStage(std::span<float> interleavedSamples, float& smoothedGain) const noexcept {
    const unsigned int numChannels = std::max(1u, output_.channels());
    const float gain = masterGain_.load(std::memory_order_acquire);
    const bool muted = muted_.load(std::memory_order_acquire);
    const float targetGain = muted ? 0.0f : gain;
    const std::size_t totalFrames = interleavedSamples.size() / numChannels;

    // Smooth once per frame so stereo channels stay balanced and rate does not scale with channels.
    const float coeff = 1.0f - std::exp(-1.0f / static_cast<float>(kMasterGainSmoothSeconds * std::max(1u, output_.sampleRate())));
    for (std::size_t f = 0; f < totalFrames; ++f) {
        smoothedGain += (targetGain - smoothedGain) * coeff;
        const std::size_t base = f * numChannels;
        for (unsigned int ch = 0; ch < numChannels; ++ch) {
            interleavedSamples[base + ch] = limitSample(interleavedSamples[base + ch] * smoothedGain);
        }
    }
}

void AudioEngine::audioThreadLoop() {
    trySetRealtimePriority();

    const unsigned int numChannels = output_.channels();
    // Pre-allocated outside the real-time write loop to avoid heap allocations
    std::vector<float> interleavedBuffer(static_cast<std::size_t>(periodFrames_) * numChannels, 0.0f);
    float smoothedMasterGain = masterGain_.load(std::memory_order_acquire);

    while (running_.load(std::memory_order_acquire)) {
        std::span<float> bufferSpan(interleavedBuffer);

        AudioProcessFn fn = callbackFn_.load(std::memory_order_acquire);
        void* ctx = callbackCtx_.load(std::memory_order_acquire);
        if (fn != nullptr) {
            // Time the callback (a clock read is a vDSO call, no syscall). Relaxed atomics only.
            const auto t0 = std::chrono::steady_clock::now();
            fn(ctx, interleavedBuffer.data(), periodFrames_);
            const auto us = static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());
            std::uint64_t prevMax = maxCallbackUs_.load(std::memory_order_relaxed);
            while (us > prevMax && !maxCallbackUs_.compare_exchange_weak(prevMax, us, std::memory_order_relaxed)) {}
            if (us * output_.sampleRate() > static_cast<std::uint64_t>(periodFrames_) * 1000000u) {
                lateBlocks_.fetch_add(1, std::memory_order_relaxed);
            }
        } else {
            std::fill(bufferSpan.begin(), bufferSpan.end(), 0.0f);
        }

        applyMasterStage(bufferSpan, smoothedMasterGain);

        float blockPeakL = 0.0f;
        float blockPeakR = 0.0f;
        for (snd_pcm_uframes_t f = 0; f < periodFrames_; ++f) {
            const std::size_t base = static_cast<std::size_t>(f) * numChannels;
            const float l = std::abs(interleavedBuffer[base]);
            const float r = (numChannels > 1) ? std::abs(interleavedBuffer[base + 1]) : l;
            if (std::isfinite(l) && l > blockPeakL) blockPeakL = l;
            if (std::isfinite(r) && r > blockPeakR) blockPeakR = r;
        }

        const float prevL = masterPeakLeft_.load(std::memory_order_relaxed) * 0.85f;
        const float prevR = masterPeakRight_.load(std::memory_order_relaxed) * 0.85f;
        masterPeakLeft_.store(std::max(blockPeakL, prevL), std::memory_order_release);
        masterPeakRight_.store(std::max(blockPeakR, prevR), std::memory_order_release);

        snd_pcm_sframes_t written = 0;
        int zeroWrites = 0;
        while (written < static_cast<snd_pcm_sframes_t>(periodFrames_) && running_.load(std::memory_order_acquire)) {
            const auto remaining = static_cast<snd_pcm_uframes_t>(static_cast<snd_pcm_sframes_t>(periodFrames_) - written);
            const std::size_t offset = static_cast<std::size_t>(written) * numChannels;
            std::span<const float> slice(interleavedBuffer.data() + offset, static_cast<std::size_t>(remaining) * numChannels);

            // Write audio frames to ALSA
            const snd_pcm_sframes_t result = output_.writeFrames(slice, remaining);
            if (result == -EPIPE) {
                // Buffer underrun occured. recover and keep going
                const int recErr = output_.recoverUnderrun();
                if (recErr < 0) {
                    lastError_.store(recErr, std::memory_order_release);
                    running_.store(false, std::memory_order_release);
                    break;
                }
                zeroWrites = 0;
            } else if (result == -ESTRPIPE) {
                const int recErr = output_.recoverSuspended();
                if (recErr == -EAGAIN) {
                    // The device is still waking up. Skip the rest of this period, but wait a
                    // moment first: nothing here blocks now, so without it this loop would spin
                    // at real-time priority and run the playhead ahead until the device is back.
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    break;
                }
                if (recErr < 0) {
                    lastError_.store(recErr, std::memory_order_release);
                    running_.store(false, std::memory_order_release);
                    break;
                }
                zeroWrites = 0;
            } else if (result < 0) {
                lastError_.store(static_cast<int>(result), std::memory_order_release);
                running_.store(false, std::memory_order_release);
                break;
            } else if (result == 0) {
                output_.recordZeroFrameWrite();
                if (++zeroWrites >= kMaxZeroFrameWritesPerPeriod) {
                    lastError_.store(-EIO, std::memory_order_release);
                    running_.store(false, std::memory_order_release);
                    break;
                }
            } else {
                written += result;
                zeroWrites = 0;
            }
        }
    }

    const int drainErr = output_.drain();
    if (drainErr < 0 && lastError_.load(std::memory_order_acquire) == 0)
        lastError_.store(drainErr, std::memory_order_release);
}

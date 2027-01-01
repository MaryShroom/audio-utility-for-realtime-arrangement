#include "OfflineRenderer.hpp"
#include "AutomationLane.hpp"
#include "Transport.hpp"

#include "dr_wav.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <array>
#include <span>
#include <vector>
#include <cmath>
#include <limits>

namespace {

// Frames in one beat at the session's tempo (120 BPM when the tempo is bad).
double sessionFramesPerBeat(const ProjectSession& session, unsigned int sampleRate) noexcept {
    const double bpm = (std::isfinite(session.transport.bpm) && session.transport.bpm > 0.0)
        ? session.transport.bpm
        : 120.0;
    return static_cast<double>(sampleRate) * 60.0 / bpm;
}

std::size_t inferSessionTotalFrames(const ProjectSession& session, unsigned int sampleRate) noexcept {
    constexpr std::size_t kMaxSafeFrames = (std::numeric_limits<std::size_t>::max)() / 4;
    std::size_t maxFrames = 0;
    const double framesPerBeat = sessionFramesPerBeat(session, sampleRate);

    for (const auto& track : session.tracks) {
        for (const auto& clip : track.clips) {
            if (clip.timelineStartFrame <= kMaxSafeFrames &&
                clip.lengthFrames <= kMaxSafeFrames - clip.timelineStartFrame) {
                const std::size_t endFrame = clip.timelineStartFrame + clip.lengthFrames;
                if (endFrame > maxFrames) maxFrames = endFrame;
            }
        }
        for (const auto& lane : track.automationLanes) {
            for (const auto& pt : lane.points()) {
                const double ptFrames = pt.beat * framesPerBeat;
                if (std::isfinite(ptFrames) && ptFrames >= 0.0 && ptFrames <= static_cast<double>(kMaxSafeFrames)) {
                    maxFrames = std::max(maxFrames, static_cast<std::size_t>(ptFrames));
                }
            }
        }
    }

    const double bpm = (std::isfinite(session.transport.bpm) && session.transport.bpm > 0.0)
        ? session.transport.bpm
        : 120.0;
    const double secondsPerBeat = 60.0 / bpm;
    // MIDI clips of format-2 tracks end where their instances end.
    for (const auto& track : session.tracks) {
        for (const auto& mi : track.midiInstances) {
            const double endBeat = std::max(0.0, mi.startBeat + mi.lengthBeats);
            const double framesD = endBeat * secondsPerBeat * static_cast<double>(sampleRate);
            if (std::isfinite(framesD) && framesD >= 0.0 && framesD <= static_cast<double>(kMaxSafeFrames)) {
                maxFrames = std::max(maxFrames, static_cast<std::size_t>(framesD));
            }
        }
    }
    for (const auto& mc : session.midiClips) {
        const double endBeat = std::max(0.0, mc.startBeat + mc.lengthBeats);
        const double framesD = endBeat * secondsPerBeat * static_cast<double>(sampleRate);
        if (std::isfinite(framesD) && framesD >= 0.0 &&
            framesD <= static_cast<double>(kMaxSafeFrames)) {
            const auto endFrame = static_cast<std::size_t>(framesD);
            if (endFrame > maxFrames) maxFrames = endFrame;
        }
    }

    return maxFrames;
}

} // namespace

struct OfflineRenderJob::Wav {
    drwav wav{};
    bool open{false};
};

OfflineRenderJob::OfflineRenderJob() = default;

OfflineRenderJob::~OfflineRenderJob() { close(); }

void OfflineRenderJob::close() noexcept {
    if (wav_ && wav_->open) {
        drwav_uninit(&wav_->wav);   // writes the final header
        wav_->open = false;
    }
}

void OfflineRenderJob::cancel() noexcept {
    const bool wasRunning = running_;
    close();
    running_ = false;
    ok_ = false;
    if (wasRunning && !config_.outputWavPath.empty()) std::remove(config_.outputWavPath.c_str());   // a half file is no use
    if (wasRunning) error_ = "Cancelled";
}

bool OfflineRenderJob::start(
    const ProjectSession& session, Mixer& mixer, const OfflineRenderConfig& config, Transport* transport,
    const MidiPattern* midiPattern, const MidiClipInstance* midiInstance, PolySynth<16>* synth, Metronome* metronome
) {
    close();
    running_ = ok_ = false;
    error_.clear();
    rendered_ = total_ = 0;

    if (config.outputWavPath.empty()) { error_ = "Output WAV path is empty"; return false; }
    if (config.sampleRate == 0 || config.periodFrames == 0) { error_ = "Invalid sampleRate or periodFrames"; return false; }

    session_ = session;
    mixer_ = &mixer;
    config_ = config;
    midiPattern_ = midiPattern;
    midiInstance_ = midiInstance;
    synth_ = synth;
    metronome_ = metronome;

    const std::size_t baseFrames = (config.totalFrames > 0) ? config.totalFrames
                                                            : inferSessionTotalFrames(session_, config.sampleRate);
    constexpr std::size_t kMaxTotal = (std::numeric_limits<std::size_t>::max)() / 2;
    const std::size_t safeTail = std::min(config.tailFrames, kMaxTotal);
    total_ = (baseFrames <= kMaxTotal - safeTail) ? (baseFrames + safeTail) : kMaxTotal;
    if (baseFrames == 0) { error_ = "Nothing to render (the project is empty)"; total_ = 0; return false; }

    drwav_data_format wavFormat{};
    wavFormat.container = drwav_container_riff;
    wavFormat.format = DR_WAVE_FORMAT_IEEE_FLOAT;
    wavFormat.channels = 2;
    wavFormat.sampleRate = config.sampleRate;
    wavFormat.bitsPerSample = 32;

    wav_ = std::make_unique<Wav>();
    if (!drwav_init_file_write(&wav_->wav, config.outputWavPath.c_str(), &wavFormat, nullptr)) {
        error_ = "Failed to open output WAV file for writing: " + config.outputWavPath;
        wav_.reset();
        return false;
    }
    wav_->open = true;

    transport_ = (transport != nullptr) ? transport : &ownTransport_;
    transport_->stop();   // frame 0
    transport_->setBpm(session_.transport.bpm);
    transport_->setTimeSignature(session_.transport.timeSignatureNumerator, session_.transport.timeSignatureDenominator);
    transport_->setPpq(session_.transport.ppq);
    transport_->play();

    mixer_->prepare(config.periodFrames, static_cast<double>(config.sampleRate));
    mixer_->restartAutomation();   // the lanes start from their first value
    skip_ = config.renderTracks ? static_cast<std::size_t>(mixer_->totalLatencySamples()) : 0;
    heldBack_.prepare(skip_);
    heldBackHot_ = false;
    haveMasterGain_ = false;
    extraLeft_.assign(config.periodFrames, 0.0f);
    extraRight_.assign(config.periodFrames, 0.0f);
    total_ += skip_;
    if (synth_ != nullptr && config.renderSynth) synth_->prepare(static_cast<double>(config.sampleRate));
    if (metronome_ != nullptr && config.renderMetronome) metronome_->prepare(static_cast<double>(config.sampleRate));

    synthMono_.assign(config.periodFrames, 0.0f);
    clickMono_.assign(config.periodFrames, 0.0f);
    mixLeft_.assign(config.periodFrames, 0.0f);
    mixRight_.assign(config.periodFrames, 0.0f);
    interleaved_.assign(config.periodFrames * 2, 0.0f);
    running_ = true;
    return true;
}

bool OfflineRenderJob::step(double budgetSeconds) {
    if (!running_) return false;
    const auto t0 = std::chrono::steady_clock::now();
    constexpr std::size_t kMaxBlockEvents = 256;
    std::array<MidiEvent, kMaxBlockEvents> blockEvents{};
    const double sampleRateD = static_cast<double>(config_.sampleRate);

    do {
        if (rendered_ >= total_) {   // done
            close();
            running_ = false;
            ok_ = true;
            return false;
        }
        const std::size_t nFrames = std::min(config_.periodFrames, total_ - rendered_);
        // advance(), not advanceSegments(): a render plays straight through and ignores the loop.
        const std::size_t blockStartFrame = transport_->advance(nFrames);

        std::fill_n(synthMono_.begin(), nFrames, 0.0f);
        std::fill_n(clickMono_.begin(), nFrames, 0.0f);
        std::fill_n(mixLeft_.begin(), nFrames, 0.0f);
        std::fill_n(mixRight_.begin(), nFrames, 0.0f);

        if (synth_ != nullptr && config_.renderSynth && midiPattern_ != nullptr && midiInstance_ != nullptr) {
            const std::size_t eventCount = MidiClipScheduler::collectBlockEvents(
                *midiPattern_, *midiInstance_, *transport_, blockStartFrame, nFrames, sampleRateD,
                std::span<MidiEvent>(blockEvents));
            const auto activeEvents = std::span<MidiEvent>(blockEvents).subspan(0, eventCount);
            if (eventCount > 1) {
                std::stable_sort(activeEvents.begin(), activeEvents.end(),
                                 [](const MidiEvent& a, const MidiEvent& b) noexcept { return a.sampleOffset < b.sampleOffset; });
            }
            synth_->renderBlock(std::span<float>(synthMono_).first(nFrames), nFrames, activeEvents);
        }
        if (metronome_ != nullptr && config_.renderMetronome) {
            metronome_->renderBlock(std::span<float>(clickMono_).first(nFrames), *transport_, blockStartFrame, nFrames);
        }
        if (config_.renderTracks) {
            mixer_->renderMaster(blockStartFrame, nFrames, std::span<float>(mixLeft_).first(nFrames),
                                 std::span<float>(mixRight_).first(nFrames));
        }

        for (std::size_t i = 0; i < nFrames; ++i) extraLeft_[i] = extraRight_[i] = synthMono_[i] + clickMono_[i];
        if (skip_ > 0) {
            heldBack_.processDelayed(skip_, heldBackHot_, std::span<float>(extraLeft_).first(nFrames),
                                     std::span<float>(extraRight_).first(nFrames));
        }
        // The master fader (and its lane), like the live output: a glide from last block's level to this block's.
        float gainFrom = 1.0f, gainTo = 1.0f;
        if (config_.masterGain != nullptr) {
            gainTo = std::clamp(config_.masterGain->load(std::memory_order_acquire), 0.0f, kMasterGainMax);
            gainFrom = haveMasterGain_ ? lastMasterGain_ : gainTo;
            lastMasterGain_ = gainTo;
            haveMasterGain_ = true;
        }
        const float gainStep = (gainTo - gainFrom) / static_cast<float>(nFrames);
        for (std::size_t i = 0; i < nFrames; ++i) {
            const float gain = gainFrom + gainStep * static_cast<float>(i + 1);
            interleaved_[i * 2] = std::clamp((extraLeft_[i] + mixLeft_[i]) * gain, -1.0f, 1.0f);
            interleaved_[i * 2 + 1] = std::clamp((extraRight_[i] + mixRight_[i]) * gain, -1.0f, 1.0f);
        }
        // The first skip_ frames of the render are the mixer catching up (silence): not written.
        const std::size_t drop = rendered_ < skip_ ? std::min(nFrames, skip_ - rendered_) : 0;
        const std::size_t toWrite = nFrames - drop;
        const drwav_uint64 written = toWrite == 0 ? 0 : drwav_write_pcm_frames(&wav_->wav, static_cast<drwav_uint64>(toWrite), interleaved_.data() + drop * 2);
        if (written != static_cast<drwav_uint64>(toWrite)) {
            rendered_ += drop + static_cast<std::size_t>(written);
            close();
            running_ = false;
            ok_ = false;
            error_ = "Short write while exporting WAV frames (disk full?)";
            std::remove(config_.outputWavPath.c_str());
            return false;
        }
        rendered_ += nFrames;
    } while (std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < budgetSeconds);

    return true;
}

OfflineRenderResult renderSessionToWav(
    const ProjectSession& session,
    Mixer& mixer,
    const MidiPattern* midiPattern,
    const MidiClipInstance* midiInstance,
    PolySynth<16>* synth,
    Metronome* metronome,
    const OfflineRenderConfig& config,
    const std::function<void(std::size_t renderedFrames, std::size_t totalFrames)>& onProgress
) {
    OfflineRenderJob job;
    if (!job.start(session, mixer, config, nullptr, midiPattern, midiInstance, synth, metronome)) {
        return OfflineRenderResult{.ok = false, .renderedFrames = 0, .error = job.error()};
    }
    while (job.step(1.0)) {
        if (onProgress) onProgress(job.renderedFrames(), job.totalFrames());
    }
    if (onProgress && job.ok()) onProgress(job.renderedFrames(), job.totalFrames());
    return OfflineRenderResult{.ok = job.ok(), .renderedFrames = job.renderedFrames(), .error = job.error()};
}

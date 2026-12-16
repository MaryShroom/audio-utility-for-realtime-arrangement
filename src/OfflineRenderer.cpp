#include "OfflineRenderer.hpp"
#include "AutomationLane.hpp"
#include "Transport.hpp"

#include "dr_wav.h"

#include <algorithm>
#include <array>
#include <span>
#include <vector>
#include <cmath>
#include <limits>

namespace {

void applySessionAutomationForFrame(
    Mixer& mixer,
    const ProjectSession& session,
    std::size_t frame
) noexcept {
    const std::size_t count = std::min(mixer.trackCount(), session.tracks.size());
    for (std::size_t i = 0; i < count; ++i) {
        MixerTrack& mTrack = mixer.trackAt(i);
        for (const AutomationLane& lane : session.tracks[i].automationLanes) {
            if (lane.targetParam() == "track.gain") {
                mTrack.setGain(lane.valueAtFrame(frame));
            } else if (lane.targetParam() == "track.pan") {
                mTrack.setPan(lane.valueAtFrame(frame));
            }
        }
    }
}

std::size_t inferSessionTotalFrames(const ProjectSession& session, unsigned int sampleRate) noexcept {
    constexpr std::size_t kMaxSafeFrames = (std::numeric_limits<std::size_t>::max)() / 4;
    std::size_t maxFrames = 0;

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
                if (pt.frame <= kMaxSafeFrames && pt.frame > maxFrames) maxFrames = pt.frame;
            }
        }
    }

    const double bpm = (std::isfinite(session.transport.bpm) && session.transport.bpm > 0.0)
        ? session.transport.bpm
        : 120.0;
    const double secondsPerBeat = 60.0 / bpm;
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
    if (config.outputWavPath.empty()) {
        return OfflineRenderResult{.ok = false, .renderedFrames = 0, .error = "Output WAV path is empty"};
    }
    if (config.sampleRate == 0 || config.periodFrames == 0) {
        return OfflineRenderResult{.ok = false, .renderedFrames = 0, .error = "Invalid sampleRate or periodFrames"};
    }

    const std::size_t baseFrames = (config.totalFrames > 0)
        ? config.totalFrames
        : inferSessionTotalFrames(session, config.sampleRate);

    constexpr std::size_t kMaxTotal = (std::numeric_limits<std::size_t>::max)() / 2;
    const std::size_t safeTail = std::min(config.tailFrames, kMaxTotal);
    const std::size_t totalFrames = (baseFrames <= kMaxTotal - safeTail)
        ? (baseFrames + safeTail)
        : kMaxTotal;

    if (totalFrames == 0) {
        return OfflineRenderResult{.ok = false, .renderedFrames = 0, .error = "Nothing to render (totalFrames is 0)"};
    }

    drwav_data_format wavFormat{};
    wavFormat.container = drwav_container_riff;
    wavFormat.format = DR_WAVE_FORMAT_IEEE_FLOAT;
    wavFormat.channels = 2;
    wavFormat.sampleRate = config.sampleRate;
    wavFormat.bitsPerSample = 32;

    drwav wav{};
    if (!drwav_init_file_write(&wav, config.outputWavPath.c_str(), &wavFormat, nullptr)) {
        return OfflineRenderResult{
            .ok = false,
            .renderedFrames = 0,
            .error = "Failed to open output WAV file for writing: " + config.outputWavPath
        };
    }

    Transport offlineTransport;
    offlineTransport.setBpm(session.transport.bpm);
    offlineTransport.setTimeSignature(
        session.transport.timeSignatureNumerator,
        session.transport.timeSignatureDenominator
    );
    offlineTransport.setPpq(session.transport.ppq);
    offlineTransport.play();

    mixer.prepare(config.periodFrames);
    if (synth != nullptr && config.renderSynth) {
        synth->prepare(static_cast<double>(config.sampleRate));
    }
    if (metronome != nullptr && config.renderMetronome) {
        metronome->prepare(static_cast<double>(config.sampleRate));
    }

    constexpr std::size_t kMaxBlockEvents = 256;
    std::vector<float> synthMono(config.periodFrames, 0.0f);
    std::vector<float> clickMono(config.periodFrames, 0.0f);
    std::vector<float> mixLeft(config.periodFrames, 0.0f);
    std::vector<float> mixRight(config.periodFrames, 0.0f);
    std::vector<float> interleaved(config.periodFrames * 2, 0.0f);
    std::array<MidiEvent, kMaxBlockEvents> blockEvents{};

    const double sampleRateD = static_cast<double>(config.sampleRate);
    std::size_t rendered = 0;

    while (rendered < totalFrames) {
        const std::size_t nFrames = std::min(config.periodFrames, totalFrames - rendered);
        const std::size_t blockStartFrame = offlineTransport.advance(nFrames);

        std::fill_n(synthMono.begin(), nFrames, 0.0f);
        std::fill_n(clickMono.begin(), nFrames, 0.0f);
        std::fill_n(mixLeft.begin(), nFrames, 0.0f);
        std::fill_n(mixRight.begin(), nFrames, 0.0f);

        std::size_t eventCount = 0;
        if (synth != nullptr && config.renderSynth &&
            midiPattern != nullptr && midiInstance != nullptr) {
            eventCount = MidiClipScheduler::collectBlockEvents(
                *midiPattern,
                *midiInstance,
                offlineTransport,
                blockStartFrame,
                nFrames,
                sampleRateD,
                std::span<MidiEvent>(blockEvents)
            );
            const auto activeEvents = std::span<MidiEvent>(blockEvents).subspan(0, eventCount);
            if (eventCount > 1) {
                std::stable_sort(activeEvents.begin(), activeEvents.end(),
                    [](const MidiEvent& a, const MidiEvent& b) noexcept {
                        return a.sampleOffset < b.sampleOffset;
                    });
            }
            synth->renderBlock(
                std::span<float>(synthMono).first(nFrames),
                nFrames,
                activeEvents
            );
        }

        if (metronome != nullptr && config.renderMetronome) {
            metronome->renderBlock(
                std::span<float>(clickMono).first(nFrames),
                offlineTransport,
                blockStartFrame,
                nFrames
            );
        }

        if (config.renderTracks) {
            applySessionAutomationForFrame(mixer, session, blockStartFrame);
            mixer.renderMaster(
                blockStartFrame,
                nFrames,
                std::span<float>(mixLeft).first(nFrames),
                std::span<float>(mixRight).first(nFrames)
            );
        }

        for (std::size_t i = 0; i < nFrames; ++i) {
            const float l = std::clamp(synthMono[i] + clickMono[i] + mixLeft[i], -1.0f, 1.0f);
            const float r = std::clamp(synthMono[i] + clickMono[i] + mixRight[i], -1.0f, 1.0f);
            interleaved[i * 2] = l;
            interleaved[i * 2 + 1] = r;
        }

        const drwav_uint64 framesWritten = drwav_write_pcm_frames(
            &wav,
            static_cast<drwav_uint64>(nFrames),
            interleaved.data()
        );
        if (framesWritten != static_cast<drwav_uint64>(nFrames)) {
            rendered += static_cast<std::size_t>(framesWritten);
            drwav_uninit(&wav);
            return OfflineRenderResult{
                .ok = false,
                .renderedFrames = rendered,
                .error = "Short write while exporting WAV frames"
            };
        }

        rendered += nFrames;
        if (onProgress) {
            onProgress(rendered, totalFrames);
        }
    }

    drwav_uninit(&wav);
    return OfflineRenderResult{.ok = true, .renderedFrames = rendered, .error = {}};
}

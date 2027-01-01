#pragma once

#include "Metronome.hpp"
#include "MidiClip.hpp"
#include "Mixer.hpp"
#include "PolySynth.hpp"
#include "ProjectSerializer.hpp"

#include "Transport.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct OfflineRenderConfig {
    std::string outputWavPath{"bounce.wav"};
    unsigned int sampleRate{48000};
    std::size_t periodFrames{512};
    std::size_t totalFrames{0};
    std::size_t tailFrames{0};
    bool renderTracks{true};
    bool renderSynth{true};
    bool renderMetronome{false};
    // The master fader: its level (and the master lane, which moves it: attach the same atomic to the mixer with
    // Mixer::attachMasterGain) is applied to the whole mix, block by block with a glide. nullptr = no master gain.
    std::atomic<float>* masterGain{nullptr};
};

struct OfflineRenderResult {
    bool ok{false};
    std::size_t renderedFrames{0};
    std::string error;

    [[nodiscard]] explicit operator bool() const noexcept { return ok; }
};

// A render that is done a little at a time, so the UI thread can run it between frames (the
// audio engine must be stopped meanwhile: the job drives the live Mixer). Typical use:
//   job.start(...); while (job.step(0.01)) { /* draw a frame, show job.fraction() */ }
// then job.ok() / job.error(). cancel() (or the destructor) closes the file; cancel() also deletes it.
class OfflineRenderJob {
public:
    OfflineRenderJob();
    ~OfflineRenderJob();
    OfflineRenderJob(const OfflineRenderJob&) = delete;
    OfflineRenderJob& operator=(const OfflineRenderJob&) = delete;

    // `transport`: the clock the mixer's MIDI tracks read (see Mixer::setMidiSource). Pass the one
    // you gave the mixer; it is set to the session's tempo and started from frame 0. Without one the
    // job uses its own (right only for audio-only mixers). The mixer is prepared for
    // config.periodFrames, which should be the audio engine's period so its buffers stay as they were.
    // The last four are the old single-synth path, kept for renderSessionToWav; pass nullptr.
    bool start(const ProjectSession& session, Mixer& mixer, const OfflineRenderConfig& config,
               Transport* transport = nullptr, const MidiPattern* midiPattern = nullptr,
               const MidiClipInstance* midiInstance = nullptr, PolySynth<16>* synth = nullptr,
               Metronome* metronome = nullptr);

    // Renders blocks for about `budgetSeconds`. True while there is more to do.
    bool step(double budgetSeconds);
    void cancel() noexcept;

    [[nodiscard]] bool running() const noexcept { return running_; }
    [[nodiscard]] bool ok() const noexcept { return ok_; }
    [[nodiscard]] const std::string& error() const noexcept { return error_; }
    [[nodiscard]] std::size_t renderedFrames() const noexcept { return rendered_; }
    [[nodiscard]] std::size_t totalFrames() const noexcept { return total_; }
    [[nodiscard]] float fraction() const noexcept {
        return total_ == 0 ? 0.0f : static_cast<float>(static_cast<double>(rendered_) / static_cast<double>(total_));
    }

private:
    struct Wav;                       // dr_wav state, kept out of this header
    void close() noexcept;

    ProjectSession session_;
    Mixer* mixer_{nullptr};
    OfflineRenderConfig config_;
    Transport ownTransport_;
    Transport* transport_{nullptr};
    const MidiPattern* midiPattern_{nullptr};
    const MidiClipInstance* midiInstance_{nullptr};
    PolySynth<16>* synth_{nullptr};
    Metronome* metronome_{nullptr};
    std::unique_ptr<Wav> wav_;
    std::vector<float> synthMono_, clickMono_, mixLeft_, mixRight_, interleaved_;
    // Plugin delay compensation: the mixer's output is late by this many frames. They are rendered and
    // thrown away from the start of the file, and the synth and the click (which the mixer does not hold
    // back) wait the same amount so everything stays together.
    std::size_t skip_{0};
    SampleDelayLine heldBack_;
    bool heldBackHot_{false};
    float lastMasterGain_{1.0f};   // the master fader at the end of the last block (for the glide)
    bool haveMasterGain_{false};
    std::vector<float> extraLeft_, extraRight_;
    std::size_t rendered_{0};
    std::size_t total_{0};
    bool running_{false};
    bool ok_{false};
    std::string error_;
};

// Renders a session offline (faster than real time, no ALSA I/O) into a stereo WAV file.
// Must be called from a non-real-time thread.
[[nodiscard]] OfflineRenderResult renderSessionToWav(
    const ProjectSession& session,
    Mixer& mixer,
    const MidiPattern* midiPattern,
    const MidiClipInstance* midiInstance,
    PolySynth<16>* synth,
    Metronome* metronome,
    const OfflineRenderConfig& config,
    const std::function<void(std::size_t renderedFrames, std::size_t totalFrames)>& onProgress = {}
);

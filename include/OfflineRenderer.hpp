#pragma once

#include "Metronome.hpp"
#include "MidiClip.hpp"
#include "Mixer.hpp"
#include "PolySynth.hpp"
#include "ProjectSerializer.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

struct OfflineRenderConfig {
    std::string outputWavPath{"bounce.wav"};
    unsigned int sampleRate{48000};
    std::size_t periodFrames{512};
    std::size_t totalFrames{0};
    std::size_t tailFrames{0};
    bool renderTracks{true};
    bool renderSynth{true};
    bool renderMetronome{false};
};

struct OfflineRenderResult {
    bool ok{false};
    std::size_t renderedFrames{0};
    std::string error;

    [[nodiscard]] explicit operator bool() const noexcept { return ok; }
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

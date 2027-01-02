#pragma once

// The UI build's audio callback: song, count-in clicks and input monitoring. RtAudioContext is what the UI
// thread and the audio thread share; everything it points to must outlive the running engine.

#include "AudioEngine.hpp"
#include "LatencyCompensator.hpp"
#include "Metronome.hpp"
#include "Mixer.hpp"
#include "MonitorRing.hpp"
#include "Transport.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

inline constexpr std::size_t kMaxAudioTakes = 8;   // audio tracks that can record at once

struct RtAudioContext {
    Transport* transport{nullptr};
    Mixer* mixer{nullptr};
    Metronome* metronome{nullptr};
    float* scratchL{nullptr};
    float* scratchR{nullptr};
    float* clickScratch{nullptr};
    std::size_t scratchCap{0};
    unsigned int channels{2};
    bool wasPlaying{false};
    std::size_t tailFrames{0};   // how long the effects keep ringing after play stops (frames)
    std::size_t tailLeft{0};
    bool needClean{false};       // stopped (not paused): the next play starts with empty effects
    std::uint32_t flushSeen{0};  // ClapPluginInstance::flushGeneration() at the last block
    // The click is held back as much as the mixer holds the tracks back (plugin delay compensation), so it
    // stays together with them.
    float* clickScratch2{nullptr};   // the same size as clickScratch
    SampleDelayLine clickDelay;
    bool clickDelayHot{false};
    // Setting "Click: follows the sound": the click is delayed like the mix. Off: it plays at song time.
    std::atomic<bool> clickFollowsSound{true};

    // Input monitoring: one ring per audio take (the capture thread fills it while a take runs and its track has Monitor on).
    std::array<MonitorRing*, kMaxAudioTakes> monitors{};
    std::array<bool, kMaxAudioTakes> monitorPrimed{};   // audio thread: that ring holds enough that blocks can be filled evenly

    // Count-in before a take: the audio thread plays the clicks, then starts the transport itself, so the song
    // begins exactly where the last click ends. The UI sets the numbers, then countInActive (release); the audio
    // thread clears countInActive (release) when it has started the transport.
    std::atomic<bool> countInActive{false};
    std::size_t countInTotal{0};        // frames of the whole count-in
    std::size_t countInBeatFrames{0};
    int countInBeatsPerBar{4};
    std::size_t countInPos{0};          // audio thread: frames played so far
    // RecordSession::framesCounter() of each audio take being recorded (nullptr = none in that slot), written before
    // countInActive is set, and their values when the song started.
    std::array<const std::atomic<std::uint64_t>*, kMaxAudioTakes> captureFrames{};
    std::array<std::atomic<std::uint64_t>, kMaxAudioTakes> captureFramesAtPlay{};
};

// For AudioEngine::setCallback(); userData is an RtAudioContext*.
void rtAudioCallback(void* userData, float* interleavedSamples, snd_pcm_uframes_t frames) noexcept;

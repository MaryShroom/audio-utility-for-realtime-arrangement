#pragma once

// On-disk project model and JSON I/O. Audio clip positions are frames; MIDI and automation are beats.

#include "AudioClip.hpp"
#include "AudioClipData.hpp"
#include "AutomationLane.hpp"
#include "SynthSettings.hpp"
#include "TrackInput.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

struct ProjectSendSlot {
    std::size_t busIndex{0};
    float level{0.0f};
    bool enabled{false};
    bool preFader{false};
};

// One built-in effect in a track's or a bus's chain. Settings are saved by name, so a file keeps
// working when an effect gets more settings.
struct ProjectEffect {
    std::size_t slot{0};
    std::string type;   // AudioEffect::typeKey(), e.g. "delay"
    bool bypass{false};
    int sidechain{-1};   // the track (index in the file) an effect with a sidechain input listens to; -1 = none
    std::vector<std::pair<std::string, float>> params;
    // type "clap": which plugin (the file and the plugin's id inside it)
    std::string pluginPath;
    std::string pluginId;
    std::string pluginName;
    std::vector<std::uint8_t> pluginState;   // the plugin's own settings (CLAP state), saved as base64
};

struct ProjectReturnBus {
    float gain{1.0f};
    float pan{0.0f};
    bool mute{false};
    std::string name;   // empty = not named ("Bus N")
    std::vector<ProjectEffect> fx;   // optional in the file
    std::vector<AutomationLane> automationLanes;   // optional in the file
    bool automationOpen{false};   // the lanes are shown in the timeline (optional field)
};

struct ProjectTransportData {
    double bpm{120.0};
    int timeSignatureNumerator{4};
    int timeSignatureDenominator{4};
    int ppq{960};
    unsigned int sampleRate{48000};
};

struct ProjectAudioSource {
    std::string id;
    std::string wavPath;
    std::shared_ptr<const AudioClipData> clipData;
};

struct ProjectAudioClip {
    std::string sourceId;
    std::size_t timelineStartFrame{0};
    std::size_t sourceOffsetFrame{0};
    std::size_t lengthFrames{0};
    std::size_t fadeInFrames{0};
    std::size_t fadeOutFrames{0};
    FadeCurve fadeCurve{FadeCurve::Cosine};
    float gain{1.0f};   // optional in the file: a file without it plays at 1
};

// One MIDI clip on a track. `pattern` is an index into ProjectSession::patterns.
struct ProjectMidiInstance {
    std::size_t pattern{0};
    double startBeat{0.0};
    double lengthBeats{4.0};
    double offsetBeats{0.0};
    int transpose{0};   // semitones
};

struct ProjectTrack {
    std::string name;
    float gain{1.0f};
    float pan{0.0f};
    bool mute{false};
    bool solo{false};
    bool isMidi{false};          // format 2
    SynthSettings synth;         // MIDI tracks: the synth sound (written only when it is not the default)
    TrackInput input;            // where a take comes from (written only when it is not the default)
    std::uint8_t colour{0};      // format 2: palette index, 0 = none
    bool collapsed{false};       // timeline lane folded (an optional field: older files have none)
    bool automationOpen{false};  // automation lanes shown under the track (optional field)
    float laneHeight{0.0f};      // timeline lane height, 0 = default (an optional field)
    std::vector<ProjectMidiInstance> midiInstances;   // format 2, MIDI tracks only
    std::vector<ProjectAudioClip> clips;
    std::vector<AutomationLane> automationLanes;
    std::vector<ProjectSendSlot> sends;
    std::vector<ProjectEffect> fx;   // optional in the file: older files have none
};

struct ProjectMidiNote {
    int pitch{60};
    int velocity{100};
    int channel{0};
    double startBeat{0.0};
    double durationBeats{1.0};
};

// The notes of one pattern (format 2). Clips on MIDI tracks point at these.
struct ProjectMidiPattern {
    std::string name;
    std::vector<ProjectMidiNote> notes;
};

// Loop region in beats (format 2).
struct ProjectLoopData {
    bool has{false};
    bool on{false};
    double startBeat{0.0};
    double endBeat{0.0};
};

struct ProjectMidiClip {
    std::string name;
    double startBeat{0.0};
    double lengthBeats{4.0};
    std::vector<ProjectMidiNote> notes;
};

struct ProjectSession {
    static constexpr int kFormatVersion = 3;   // 1 files (no MIDI tracks, colours or loop) and 2 files (automation points in frames) still load
    int formatVersion{kFormatVersion};
    std::string projectName{"Untitled Project"};
    ProjectTransportData transport;
    std::vector<ProjectAudioSource> audioSources;
    std::vector<ProjectTrack> tracks;
    std::vector<ProjectMidiClip> midiClips;       // format 1 only; format 2 uses patterns + track instances
    std::vector<ProjectMidiPattern> patterns;     // format 2
    ProjectLoopData loop;                         // format 2
    bool autoRecord{false};                       // the AUTO button was on (written only when on)
    std::vector<ProjectReturnBus> returnBuses;
    ProjectReturnBus master;   // the master fader: only the automation lanes and whether they are shown are used (its level is not saved)

    [[nodiscard]] std::shared_ptr<const AudioClipData> findAudioSource(const std::string& sourceId) const noexcept {
        for (const auto& src : audioSources) {
            if (src.id == sourceId) return src.clipData;
        }
        return nullptr;
    }
};

struct ProjectSaveResult {
    bool ok{false};
    std::string error;

    [[nodiscard]] explicit operator bool() const noexcept { return ok; }
};

struct ProjectLoadResult {
    std::optional<ProjectSession> session;
    std::string error;

    [[nodiscard]] explicit operator bool() const noexcept { return session.has_value(); }
};

// Decodes one WAV for the loader. `path` is already resolved against the project folder. On failure
// return null and put a message for the user in `error`. Lets the app reuse samples it has loaded.
using AudioSourceLoader = std::function<std::shared_ptr<const AudioClipData>(
    const std::string& path, unsigned int sampleRate, std::string& error)>;

// The project as JSON text (what saveProjectToFile writes). Also handy to tell if anything changed.
[[nodiscard]] std::string projectToJson(const ProjectSession& session);

[[nodiscard]] ProjectSaveResult saveProjectToFile(
    const ProjectSession& session,
    const std::string& filePath
);

[[nodiscard]] ProjectLoadResult loadProjectFromFile(
    const std::string& filePath,
    std::optional<unsigned int> overrideSampleRate = std::nullopt,
    const AudioSourceLoader& loader = {}
);

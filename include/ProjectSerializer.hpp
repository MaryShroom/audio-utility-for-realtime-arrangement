#pragma once

#include "AudioClip.hpp"
#include "AudioClipData.hpp"
#include "AutomationLane.hpp"

#include <cstddef>
#include <cstdint>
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

struct ProjectReturnBus {
    float gain{1.0f};
    float pan{0.0f};
    bool mute{false};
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
};

struct ProjectTrack {
    std::string name;
    float gain{1.0f};
    float pan{0.0f};
    bool mute{false};
    bool solo{false};
    std::vector<ProjectAudioClip> clips;
    std::vector<AutomationLane> automationLanes;
    std::vector<ProjectSendSlot> sends;
};

struct ProjectMidiNote {
    int pitch{60};
    int velocity{100};
    int channel{0};
    double startBeat{0.0};
    double durationBeats{1.0};
};

struct ProjectMidiClip {
    std::string name;
    double startBeat{0.0};
    double lengthBeats{4.0};
    std::vector<ProjectMidiNote> notes;
};

struct ProjectSession {
    int formatVersion{1};
    std::string projectName{"Untitled Project"};
    ProjectTransportData transport;
    std::vector<ProjectAudioSource> audioSources;
    std::vector<ProjectTrack> tracks;
    std::vector<ProjectMidiClip> midiClips;
    std::vector<ProjectReturnBus> returnBuses;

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

[[nodiscard]] ProjectSaveResult saveProjectToFile(
    const ProjectSession& session,
    const std::string& filePath
);

[[nodiscard]] ProjectLoadResult loadProjectFromFile(
    const std::string& filePath,
    std::optional<unsigned int> overrideSampleRate = std::nullopt
);

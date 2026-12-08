#include "ProjectSerializer.hpp"

#include <iostream>
#include <memory>

int main() {
    constexpr unsigned int kSampleRate = 48000;
    const std::string wavPath = "phase4_capture_test.wav";
    const std::string projectPath = "test_session.aura.json";

    AudioClipData rawClip = AudioClipData::loadFromWavFile(wavPath, kSampleRate);
    auto sharedClip = std::make_shared<const AudioClipData>(std::move(rawClip));

    ProjectSession session;
    session.formatVersion = 1;
    session.projectName = "AURA Phase 4 RoundTrip";
    session.transport.bpm = 124.0;
    session.transport.timeSignatureNumerator = 4;
    session.transport.timeSignatureDenominator = 4;
    session.transport.ppq = 960;
    session.transport.sampleRate = kSampleRate;

    session.audioSources.push_back(ProjectAudioSource{
        .id = "src_capture_1",
        .wavPath = wavPath,
        .clipData = sharedClip
    });

    ProjectTrack track;
    track.name = "Main Audio";
    track.gain = 0.85f;
    track.pan = -0.15f;
    track.mute = false;
    track.solo = true;

    const std::size_t clipLen = std::min<std::size_t>(sharedClip->frameCount(), kSampleRate);
    track.clips.push_back(ProjectAudioClip{
        .sourceId = "src_capture_1",
        .timelineStartFrame = 480,
        .sourceOffsetFrame = 480,
        .lengthFrames = clipLen,
        .fadeInFrames = 240,
        .fadeOutFrames = 240,
        .fadeCurve = FadeCurve::Cosine
    });

    AutomationLane gainLane("track.gain", 1.0f);
    gainLane.addOrSetPoint(0, 0.25f);
    gainLane.addOrSetPoint(kSampleRate, 1.0f);
    track.automationLanes.push_back(std::move(gainLane));

    session.tracks.push_back(std::move(track));

    ProjectMidiClip midiClip;
    midiClip.name = "Bass Pattern";
    midiClip.startBeat = 0.0;
    midiClip.lengthBeats = 4.0;
    midiClip.notes.push_back(ProjectMidiNote{
        .pitch = 36,
        .velocity = 110,
        .channel = 0,
        .startBeat = 0.0,
        .durationBeats = 1.0
    });
    session.midiClips.push_back(std::move(midiClip));

    const ProjectSaveResult saveRes = saveProjectToFile(session, projectPath);
    if (!saveRes) {
        std::cerr << "Save failed: " << saveRes.error << '\n';
        return 1;
    }

    const ProjectLoadResult loadRes = loadProjectFromFile(projectPath, kSampleRate);
    if (!loadRes || !loadRes.session) {
        std::cerr << "Load failed: " << loadRes.error << '\n';
        return 1;
    }

    const ProjectSession& loaded = *loadRes.session;
    const auto loadedData = loaded.findAudioSource("src_capture_1");

    std::cout << "Project: " << loaded.projectName
              << " | BPM: " << loaded.transport.bpm
              << " | Sources: " << loaded.audioSources.size()
              << " | Tracks: " << loaded.tracks.size()
              << " | Clips on T0: " << (loaded.tracks.empty() ? 0 : loaded.tracks[0].clips.size())
              << " | Auto pts: " << (loaded.tracks.empty() || loaded.tracks[0].automationLanes.empty()
                                        ? 0 : loaded.tracks[0].automationLanes[0].size())
              << " | MIDI clips: " << loaded.midiClips.size()
              << " | Loaded WAV frames: " << (loadedData ? loadedData->frameCount() : 0) << '\n';

    return 0;
}

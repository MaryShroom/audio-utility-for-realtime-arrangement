#include "Metronome.hpp"
#include "MidiClip.hpp"
#include "Mixer.hpp"
#include "OfflineRenderer.hpp"
#include "PolySynth.hpp"
#include "ProjectSerializer.hpp"
#include "AudioClip.hpp"
#include "UndoStack.hpp"
#include "LatencyCompensator.hpp"
#include "ClipCommands.hpp"
#include "ClapHost.hpp"
#include "AudioEngine.hpp"
#include "ui/UiSnapshot.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {
bool approxEqual(float a, float b, float eps = 1e-5f) noexcept {
    return std::fabs(a - b) <= eps;
}

void writeLe16(std::ofstream& out, std::uint16_t v) {
    out.put(static_cast<char>(v & 0xFFu));
    out.put(static_cast<char>((v >> 8) & 0xFFu));
}

void writeLe32(std::ofstream& out, std::uint32_t v) {
    out.put(static_cast<char>(v & 0xFFu));
    out.put(static_cast<char>((v >> 8) & 0xFFu));
    out.put(static_cast<char>((v >> 16) & 0xFFu));
    out.put(static_cast<char>((v >> 24) & 0xFFu));
}

bool writeStereoSineWav(
    const std::string& path,
    std::uint32_t sampleRate,
    std::size_t frames,
    double freqHz,
    float amplitude
) {
    constexpr std::uint16_t kChannels = 2;
    constexpr std::uint16_t kBitsPerSample = 16;
    const std::uint32_t byteRate = sampleRate * kChannels * (kBitsPerSample / 8);
    const std::uint16_t blockAlign = kChannels * (kBitsPerSample / 8);
    const std::uint32_t dataBytes = static_cast<std::uint32_t>(frames * blockAlign);
    const std::uint32_t riffChunkSize = 36u + dataBytes;

    std::ofstream out(path, std::ios::binary);
    if (!out) return false;

    out.write("RIFF", 4);
    writeLe32(out, riffChunkSize);
    out.write("WAVE", 4);

    out.write("fmt ", 4);
    writeLe32(out, 16u); // PCM fmt chunk size
    writeLe16(out, 1u);  // PCM format
    writeLe16(out, kChannels);
    writeLe32(out, sampleRate);
    writeLe32(out, byteRate);
    writeLe16(out, blockAlign);
    writeLe16(out, kBitsPerSample);

    out.write("data", 4);
    writeLe32(out, dataBytes);

    constexpr double kTwoPi = 6.28318530717958647692;
    for (std::size_t i = 0; i < frames; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(sampleRate);
        const float s = std::clamp(
            static_cast<float>(std::sin(kTwoPi * freqHz * t)) * amplitude,
            -1.0f,
            1.0f
        );
        const auto pcm = static_cast<std::int16_t>(std::lrintf(s * 32767.0f));
        writeLe16(out, static_cast<std::uint16_t>(pcm));
        writeLe16(out, static_cast<std::uint16_t>(pcm));
    }

    return out.good();
}

void applySessionRoutingToMixer(const ProjectSession& session, Mixer& targetMixer) {
    const std::size_t busCount = std::min(session.returnBuses.size(), targetMixer.returnBusCount());
    for (std::size_t b = 0; b < busCount; ++b) {
        ReturnBus& bus = targetMixer.returnBusAt(b);
        const ProjectReturnBus& pBus = session.returnBuses[b];
        bus.setGain(pBus.gain);
        bus.setPan(pBus.pan);
        bus.setMute(pBus.mute);
    }

    const std::size_t trackCount = std::min(session.tracks.size(), targetMixer.trackCount());
    for (std::size_t t = 0; t < trackCount; ++t) {
        MixerTrack& mTrack = targetMixer.trackAt(t);
        const ProjectTrack& pTrack = session.tracks[t];
        mTrack.setGain(pTrack.gain);
        mTrack.setPan(pTrack.pan);
        mTrack.setMute(pTrack.mute);
        mTrack.setSolo(pTrack.solo);

        const std::size_t sendCount = std::min(pTrack.sends.size(), mTrack.sendCount());
        for (std::size_t s = 0; s < sendCount; ++s) {
            const ProjectSendSlot& pSend = pTrack.sends[s];
            mTrack.sendAt(s).configure(pSend.busIndex, pSend.level, pSend.enabled, pSend.preFader);
        }
    }
}

std::string findOptionalClapPluginPath() {
    if (const char* envPath = std::getenv("AURA_TEST_CLAP_PATH"); envPath && *envPath != '\0') {
        std::error_code ec;
        if (fs::exists(envPath, ec)) {
            return envPath;
        }
    }

    std::vector<fs::path> searchDirs{"/usr/lib/clap"};
    if (const char* home = std::getenv("HOME"); home && *home != '\0') {
        searchDirs.push_back(fs::path(home) / ".clap");
    }

    for (const auto& dir : searchDirs) {
        std::error_code ec;
        if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) continue;
        for (const auto& entry : fs::recursive_directory_iterator(dir, ec)) {
            if (entry.is_regular_file(ec) && entry.path().extension() == ".clap") {
                return entry.path().string();
            }
        }
    }

    return {};
}

void cleanupTestArtifacts(const std::vector<std::string>& paths) noexcept {
    for (const auto& p : paths) {
        std::error_code ec;
        fs::remove(p, ec);
    }
}
} // namespace

int main() {
    constexpr unsigned int kSampleRate = 48000;
    constexpr std::size_t kPeriod = 512;
    constexpr std::size_t kTotalFrames = kSampleRate * 2; // 2 seconds offline bounce
    const std::string bouncePath = "test_bounce.wav";
    const std::string sineWavPath = "test_aux_sine.wav";
    const std::string projectPath = "test_routing_project.json";
    const std::string invalidClapPath = "test_invalid_plugin.clap";
    const std::vector<std::string> tempArtifacts{
        bouncePath, sineWavPath, projectPath, invalidClapPath
    };

    ProjectSession session;
    session.formatVersion = 1;
    session.projectName = "AURA Offline Bounce Test";
    session.transport.bpm = 120.0;
    session.transport.timeSignatureNumerator = 4;
    session.transport.timeSignatureDenominator = 4;
    session.transport.ppq = 960;
    session.transport.sampleRate = kSampleRate;

    MidiClip midiClip{0.0, 0.0};
    midiClip.addNote(MidiNote{
        .pitch = 60,
        .velocity = 100,
        .channel = 0,
        .startBeat = 0.0,
        .durationBeats = 0.9
    });
    midiClip.addNote(MidiNote{
        .pitch = 64,
        .velocity = 95,
        .channel = 0,
        .startBeat = 1.0,
        .durationBeats = 0.9
    });
    midiClip.addNote(MidiNote{
        .pitch = 67,
        .velocity = 100,
        .channel = 0,
        .startBeat = 2.0,
        .durationBeats = 0.9
    });

    PolySynth<16> synth;
    synth.prepare(static_cast<double>(kSampleRate));
    synth.setWaveform(SynthWaveform::Triangle);
    synth.setAdsr(0.005f, 0.06f, 0.75f, 0.12f);
    synth.setMasterGain(0.6f);

    Metronome metronome;
    metronome.prepare(static_cast<double>(kSampleRate));
    metronome.setEnabled(false);
    metronome.setGain(0.08f);

    Mixer mixer;
    mixer.prepare(kPeriod);

    OfflineRenderConfig config{
        .outputWavPath = bouncePath,
        .sampleRate = kSampleRate,
        .periodFrames = kPeriod,
        .totalFrames = kTotalFrames,
        .renderTracks = true,
        .renderSynth = true,
        .renderMetronome = true
    };

    std::size_t lastProgressFrames = 0;
    const OfflineRenderResult res = renderSessionToWav(
        session,
        mixer,
        &midiClip,
        &synth,
        &metronome,
        config,
        [&](std::size_t renderedFrames, std::size_t /*totalFrames*/) {
            lastProgressFrames = renderedFrames;
        }
    );

    if (!res) {
        std::cerr << "Offline render failed: " << res.error << '\n';
        cleanupTestArtifacts(tempArtifacts);
        return 1;
    }

    const AudioClipData bounced = AudioClipData::loadFromWavFile(
        bouncePath,
        std::optional<std::uint32_t>{kSampleRate}
    );

    float peak = 0.0f;
    for (float s : bounced.samples()) {
        peak = std::max(peak, std::fabs(s));
    }
    std::cout << "Bounced peak amplitude: " << peak << '\n';

    std::cout << "Bounced frames: " << res.renderedFrames
              << " | Progress final: " << lastProgressFrames
              << " | Reloaded frames: " << bounced.frameCount()
              << " | Channels: " << bounced.channels()
              << " | SampleRate: " << bounced.sampleRate() << '\n';

    if (res.renderedFrames != kTotalFrames ||
        bounced.frameCount() != kTotalFrames ||
        bounced.channels() != 2 ||
        bounced.sampleRate() != kSampleRate) {
        std::cerr << "Bounce output mismatch!\n";
        cleanupTestArtifacts(tempArtifacts);
        return 1;
    }

    // Empty path error check
    OfflineRenderConfig badConfig = config;
    badConfig.outputWavPath.clear();
    const OfflineRenderResult badRes = renderSessionToWav(
        session, mixer, &midiClip, &synth, &metronome, badConfig
    );
    std::cout << "Empty path rejected: " << (!badRes ? "YES" : "NO")
              << " (" << badRes.error << ")\n";

    // Build a short non-zero stereo sine clip via WAV and loadFromWavFile
    constexpr std::size_t kClipFrames = kSampleRate / 4;
    if (!writeStereoSineWav(sineWavPath, kSampleRate, kClipFrames, 440.0, 0.5f)) {
        std::cerr << "Failed to write sine test WAV!\n";
        cleanupTestArtifacts(tempArtifacts);
        return 1;
    }
    const AudioClipData sineClip = AudioClipData::loadFromWavFile(
        sineWavPath,
        std::optional<std::uint32_t>{kSampleRate}
    );
    if (sineClip.empty() || sineClip.frameCount() == 0) {
        std::cerr << "Failed to load sine test WAV into AudioClipData!\n";
        cleanupTestArtifacts(tempArtifacts);
        return 1;
    }

    // --- Aux / Send Bus & Return Bus Routing Checks ---
    Mixer routingMixer;
    routingMixer.prepare(kPeriod);

    MixerTrack& auxTrack = routingMixer.addTrack("AuxTest");

    AudioClip clip{
        .data = &sineClip,
        .timelineStartFrame = 0,
        .sourceOffsetFrame = 0,
        .lengthFrames = std::min(kClipFrames, sineClip.frameCount())
    };
    auxTrack.track->addClip(clip);

    ReturnBus& bus0 = routingMixer.returnBusAt(0);
    bus0.setGain(1.0f);
    bus0.setPan(0.0f);
    bus0.setMute(false);

    std::vector<float> outL(kPeriod, 0.0f);
    std::vector<float> outR(kPeriod, 0.0f);

    // 1. Pre-fader send active even when track fader gain is 0.0f
    auxTrack.setGain(0.0f);
    auxTrack.sendAt(0).configure(0, 0.5f, true, true);
    routingMixer.resetAllPeaks();
    routingMixer.renderMaster(0, kPeriod, outL, outR);

    if (!(bus0.peakLeft() > 0.0f) || !(routingMixer.masterPeakLeft() > 0.0f)) {
        std::cerr << "Pre-fader send at gain=0 failed to feed return/master!\n";
        cleanupTestArtifacts(tempArtifacts);
        return 1;
    }
    std::cout << "Pre-fader (gain=0) bus0 peakL: " << bus0.peakLeft()
              << " | master peakL: " << routingMixer.masterPeakLeft() << '\n';

    // 2. Post-fader send stays silent when track gain is 0.0f, then rises when gain > 0.0f
    auxTrack.setGain(0.0f);
    auxTrack.sendAt(0).configure(0, 0.5f, true, false);
    routingMixer.resetAllPeaks();
    routingMixer.renderMaster(0, kPeriod, outL, outR);

    if (!approxEqual(bus0.peakLeft(), 0.0f) || !approxEqual(bus0.peakRight(), 0.0f)) {
        std::cerr << "Post-fader send at gain=0 should produce zero return bus peak!\n";
        cleanupTestArtifacts(tempArtifacts);
        return 1;
    }

    auxTrack.setGain(0.8f);
    routingMixer.resetAllPeaks();
    routingMixer.renderMaster(0, kPeriod, outL, outR);
    const float postFaderPeakAt08 = bus0.peakLeft();
    if (!(postFaderPeakAt08 > 0.0f)) {
        std::cerr << "Post-fader send at gain=0.8 failed to feed return bus!\n";
        cleanupTestArtifacts(tempArtifacts);
        return 1;
    }
    std::cout << "Post-fader (gain=0.8) bus0 peakL: " << postFaderPeakAt08 << '\n';

    // 3. Return bus pan (hard left vs hard right) & mute
    bus0.setPan(-1.0f);
    routingMixer.resetAllPeaks();
    routingMixer.renderMaster(0, kPeriod, outL, outR);
    const float hardLeftPeakL = bus0.peakLeft();
    const float hardLeftPeakR = bus0.peakRight();
    if (!(hardLeftPeakL > 0.0f) || !(hardLeftPeakR < 1e-4f)) {
        std::cerr << "Return bus hard-left pan mismatch (L=" << hardLeftPeakL
                  << ", R=" << hardLeftPeakR << ")!\n";
        cleanupTestArtifacts(tempArtifacts);
        return 1;
    }

    bus0.setPan(+1.0f);
    routingMixer.resetAllPeaks();
    routingMixer.renderMaster(0, kPeriod, outL, outR);
    const float hardRightPeakL = bus0.peakLeft();
    const float hardRightPeakR = bus0.peakRight();
    if (!(hardRightPeakR > 0.0f) || !(hardRightPeakL < 1e-4f)) {
        std::cerr << "Return bus hard-right pan mismatch (L=" << hardRightPeakL
                  << ", R=" << hardRightPeakR << ")!\n";
        cleanupTestArtifacts(tempArtifacts);
        return 1;
    }

    bus0.setPan(0.0f);
    bus0.setMute(true);
    auxTrack.setGain(0.0f); // isolate return bus contribution on master
    auxTrack.sendAt(0).configure(0, 0.5f, true, true);
    routingMixer.resetAllPeaks();
    routingMixer.renderMaster(0, kPeriod, outL, outR);
    if (!approxEqual(routingMixer.masterPeakLeft(), 0.0f) ||
        !approxEqual(routingMixer.masterPeakRight(), 0.0f)) {
        std::cerr << "Muted return bus still contributed to master!\n";
        cleanupTestArtifacts(tempArtifacts);
        return 1;
    }
    bus0.setMute(false);

    // 4. Out-of-range busIndex guard
    auxTrack.sendAt(1).configure(kMaxReturnBuses, 1.0f, true, true);
    routingMixer.renderMaster(0, kPeriod, outL, outR);
    std::cout << "Aux / Send Bus & Return Bus routing checks passed!\n";

    // --- Send & Return Bus Project Serialization & Mixer Sync Check ---
    ProjectSession routingSession;
    routingSession.formatVersion = 1;
    routingSession.projectName = "AURA Routing Serialization Test";
    routingSession.transport = session.transport;

    routingSession.returnBuses.push_back(ProjectReturnBus{
        .gain = 0.75f,
        .pan = -0.35f,
        .mute = false
    });
    routingSession.returnBuses.push_back(ProjectReturnBus{
        .gain = 0.4f,
        .pan = 0.6f,
        .mute = true
    });

    ProjectTrack serializedTrack;
    serializedTrack.name = "Lead Bus Track";
    serializedTrack.gain = 0.9f;
    serializedTrack.pan = -0.15f;
    serializedTrack.mute = false;
    serializedTrack.solo = false;
    serializedTrack.sends.push_back(ProjectSendSlot{
        .busIndex = 0,
        .level = 0.55f,
        .enabled = true,
        .preFader = true
    });
    serializedTrack.sends.push_back(ProjectSendSlot{
        .busIndex = 1,
        .level = 0.25f,
        .enabled = true,
        .preFader = false
    });
    routingSession.tracks.push_back(std::move(serializedTrack));

    const ProjectSaveResult saveRes = saveProjectToFile(routingSession, projectPath);
    if (!saveRes) {
        std::cerr << "Project save failed: " << saveRes.error << '\n';
        cleanupTestArtifacts(tempArtifacts);
        return 1;
    }

    const ProjectLoadResult loadRes = loadProjectFromFile(
        projectPath,
        std::optional<unsigned int>{kSampleRate}
    );
    if (!loadRes || !loadRes.session.has_value()) {
        std::cerr << "Project load failed: " << loadRes.error << '\n';
        cleanupTestArtifacts(tempArtifacts);
        return 1;
    }

    const ProjectSession& loaded = *loadRes.session;
    if (loaded.returnBuses.size() != 2 ||
        !approxEqual(loaded.returnBuses[0].gain, 0.75f) ||
        !approxEqual(loaded.returnBuses[0].pan, -0.35f) ||
        loaded.returnBuses[0].mute != false ||
        !approxEqual(loaded.returnBuses[1].gain, 0.4f) ||
        !approxEqual(loaded.returnBuses[1].pan, 0.6f) ||
        loaded.returnBuses[1].mute != true) {
        std::cerr << "Loaded returnBuses mismatch!\n";
        cleanupTestArtifacts(tempArtifacts);
        return 1;
    }

    if (loaded.tracks.size() != 1 || loaded.tracks[0].sends.size() != 2) {
        std::cerr << "Loaded tracks/sends count mismatch!\n";
        cleanupTestArtifacts(tempArtifacts);
        return 1;
    }

    const ProjectSendSlot& s0 = loaded.tracks[0].sends[0];
    const ProjectSendSlot& s1 = loaded.tracks[0].sends[1];
    if (s0.busIndex != 0 || !approxEqual(s0.level, 0.55f) || !s0.enabled || !s0.preFader ||
        s1.busIndex != 1 || !approxEqual(s1.level, 0.25f) || !s1.enabled || s1.preFader) {
        std::cerr << "Loaded send slots mismatch!\n";
        cleanupTestArtifacts(tempArtifacts);
        return 1;
    }

    Mixer syncedMixer;
    syncedMixer.prepare(kPeriod);
    syncedMixer.addTrack(loaded.tracks[0].name);
    applySessionRoutingToMixer(loaded, syncedMixer);

    const ReturnBus& syncedBus0 = syncedMixer.returnBusAt(0);
    const ReturnBus& syncedBus1 = syncedMixer.returnBusAt(1);
    const MixerTrack& syncedTrack = syncedMixer.trackAt(0);
    const SendSlot& syncedSend0 = syncedTrack.sendAt(0);
    const SendSlot& syncedSend1 = syncedTrack.sendAt(1);

    if (!approxEqual(syncedBus0.getGain(), 0.75f) ||
        !approxEqual(syncedBus0.getPan(), -0.35f) ||
        syncedBus0.isMuted() != false ||
        !approxEqual(syncedBus1.getGain(), 0.4f) ||
        !approxEqual(syncedBus1.getPan(), 0.6f) ||
        syncedBus1.isMuted() != true) {
        std::cerr << "Synced return buses on Mixer mismatch!\n";
        cleanupTestArtifacts(tempArtifacts);
        return 1;
    }

    if (!approxEqual(syncedTrack.getGain(), 0.9f) ||
        !approxEqual(syncedTrack.getPan(), -0.15f) ||
        syncedSend0.busIndex.load() != 0 ||
        !approxEqual(syncedSend0.level.load(), 0.55f) ||
        syncedSend0.enabled.load() != true ||
        syncedSend0.preFader.load() != true ||
        syncedSend1.busIndex.load() != 1 ||
        !approxEqual(syncedSend1.level.load(), 0.25f) ||
        syncedSend1.enabled.load() != true ||
        syncedSend1.preFader.load() != false) {
        std::cerr << "Synced track & send slots on Mixer mismatch!\n";
        cleanupTestArtifacts(tempArtifacts);
        return 1;
    }

    std::cout << "Send & Return Bus serialization & Mixer sync passed!\n";

    // --- Undo / Redo Command Stack Check ---
    {
        std::vector<AudioClip> testClips{
            AudioClip{
                .data = &sineClip,
                .timelineStartFrame = 0,
                .sourceOffsetFrame = 0,
                .lengthFrames = std::min<std::size_t>(kClipFrames, sineClip.frameCount())
            }
        };

        const AudioClip originalClip = testClips[0];
        AudioClip trimmedClip = originalClip;
        if (!trimmedClip.trimStartTo(240)) {
            std::cerr << "Failed to trim test clip for UndoStack check!\n";
            cleanupTestArtifacts(tempArtifacts);
            return 1;
        }

        UndoStack undoStack{16};
        if (undoStack.canUndo() || undoStack.canRedo()) {
            std::cerr << "Fresh UndoStack should not have undo/redo items!\n";
            cleanupTestArtifacts(tempArtifacts);
            return 1;
        }

        undoStack.execute(std::make_unique<SetAudioClipCommand>(
            testClips, 0, trimmedClip, "Trim Clip Start"
        ));

        if (!undoStack.canUndo() || undoStack.canRedo() ||
            testClips[0].timelineStartFrame != 240 ||
            testClips[0].lengthFrames != trimmedClip.lengthFrames) {
            std::cerr << "SetAudioClipCommand execute failed!\n";
            cleanupTestArtifacts(tempArtifacts);
            return 1;
        }

        if (!undoStack.undo() ||
            testClips[0].timelineStartFrame != originalClip.timelineStartFrame ||
            testClips[0].lengthFrames != originalClip.lengthFrames ||
            !undoStack.canRedo()) {
            std::cerr << "UndoStack::undo failed to restore original clip!\n";
            cleanupTestArtifacts(tempArtifacts);
            return 1;
        }

        if (!undoStack.redo() ||
            testClips[0].timelineStartFrame != 240 ||
            testClips[0].lengthFrames != trimmedClip.lengthFrames ||
            undoStack.canRedo()) {
            std::cerr << "UndoStack::redo failed to re-apply trimmed clip!\n";
            cleanupTestArtifacts(tempArtifacts);
            return 1;
        }

        std::cout << "Undo / Redo command stack checks passed!\n";
    }

    // --- Latency Compensator Alignment Check ---
    {
        constexpr std::size_t kDelayDiff = 16; // small delay so it fits inside a single 512-sample block
        LatencyCompensator latencyComp(2);
        latencyComp.setReportedLatency(0, 64);
        latencyComp.setReportedLatency(1, 64 - kDelayDiff);
        latencyComp.recalculateCompensation();
        latencyComp.prepareDelayLines(128);

        if (latencyComp.maxLatencySamples() != 64 ||
            latencyComp.compensationDelay(0) != 0 ||
            latencyComp.compensationDelay(1) != kDelayDiff) {
            std::cerr << "LatencyCompensator delay calculation mismatch!\n";
            cleanupTestArtifacts(tempArtifacts);
            return 1;
        }

        // Send an impulse (1.0f at frame 0, 0.0f thereafter) on both channels
        std::vector<float> ch0L(kPeriod, 0.0f), ch0R(kPeriod, 0.0f);
        std::vector<float> ch1L(kPeriod, 0.0f), ch1R(kPeriod, 0.0f);
        ch0L[0] = 1.0f;
        ch0R[0] = 1.0f;
        ch1L[0] = 1.0f;
        ch1R[0] = 1.0f;

        latencyComp.compensateChannel(0, ch0L, ch0R);
        latencyComp.compensateChannel(1, ch1L, ch1R);

        if (!approxEqual(ch0L[0], 1.0f) ||
            !approxEqual(ch1L[0], 0.0f) ||
            !approxEqual(ch1L[kDelayDiff], 1.0f)) {
            std::cerr << "LatencyCompensator impulse delay mismatch (expected impulse at frame "
                      << kDelayDiff << " on ch1)!\n";
            cleanupTestArtifacts(tempArtifacts);
            return 1;
        }

        std::cout << "Latency compensator alignment checks passed!\n";
    }

    // --- ClapLibrary & ClapPluginInstance Unit Checks ---
    {
        ClapLibrary missingLib;
        if (missingLib.isOpen() ||
            missingLib.open("/nonexistent_aura_path/missing_plugin.clap") ||
            missingLib.lastError().empty()) {
            std::cerr << "ClapLibrary missing path check failed!\n";
            cleanupTestArtifacts(tempArtifacts);
            return 1;
        }

        {
            std::ofstream bogus(invalidClapPath, std::ios::binary);
            bogus << "not a valid shared library";
        }
        ClapLibrary invalidLib(invalidClapPath);
        if (invalidLib.isOpen() || invalidLib.lastError().empty()) {
            std::cerr << "ClapLibrary invalid binary check failed!\n";
            cleanupTestArtifacts(tempArtifacts);
            return 1;
        }

        ClapLibrary movedFrom;
        ClapLibrary movedTo(std::move(movedFrom));
        if (movedTo.isOpen() || !movedTo.listPlugins().empty()) {
            std::cerr << "ClapLibrary default move check failed!\n";
            cleanupTestArtifacts(tempArtifacts);
            return 1;
        }

        // Invalid plugin instance fallback for syncClapPluginLatency
        {
            ClapPluginInstance invalidInst(nullptr, nullptr, nullptr, "invalid.id");
            LatencyCompensator syncComp(2);
            syncComp.setReportedLatency(1, 32);
            const std::size_t syncedLat = syncComp.syncClapPluginLatency(0, invalidInst);
            if (syncedLat != 0 ||
                syncComp.reportedLatency(0) != 0 ||
                syncComp.maxLatencySamples() != 32 ||
                syncComp.compensationDelay(0) != 32 ||
                syncComp.compensationDelay(1) != 0) {
                std::cerr << "syncClapPluginLatency with invalid plugin failed!\n";
                cleanupTestArtifacts(tempArtifacts);
                return 1;
            }
        }

        // AutomationLane -> ClapParamEvent mapping check
        {
            AutomationLane paramLane("cutoff", 0.25f);
            paramLane.addOrSetPoint(100, 0.5f);
            paramLane.addOrSetPoint(300, 0.9f);

            std::array<ClapParamEvent, 16> mappedParams{};
            const std::size_t paramCount = appendAutomationToClapParams(
                paramLane,
                50,
                512,
                1001u,
                mappedParams
            );
            if (paramCount != 3 ||
                mappedParams[0].sampleOffset != 0u ||
                !approxEqual(static_cast<float>(mappedParams[0].value), 0.5f) ||
                mappedParams[1].sampleOffset != 50u ||
                !approxEqual(static_cast<float>(mappedParams[1].value), 0.5f) ||
                mappedParams[2].sampleOffset != 250u ||
                !approxEqual(static_cast<float>(mappedParams[2].value), 0.9f)) {
                std::cerr << "appendAutomationToClapParams mapping check failed!\n";
                cleanupTestArtifacts(tempArtifacts);
                return 1;
            }
        }

        const std::string liveClapPath = findOptionalClapPluginPath();
        if (!liveClapPath.empty()) {
            ClapLibrary liveLib(liveClapPath);
            if (!liveLib.isOpen()) {
                std::cerr << "Failed to open CLAP library '" << liveClapPath
                          << "': " << liveLib.lastError() << '\n';
                cleanupTestArtifacts(tempArtifacts);
                return 1;
            }

            const std::vector<ClapPluginInfo> plugins = liveLib.listPlugins();
            if (!plugins.empty()) {
                ClapPluginInstance inst = liveLib.createInstance(plugins.front().id);
                if (!inst.isValid()) {
                    std::cerr << "Failed to create CLAP instance '" << plugins.front().id
                              << "': " << inst.lastError() << '\n';
                    cleanupTestArtifacts(tempArtifacts);
                    return 1;
                }

                if (inst.activate(static_cast<double>(kSampleRate), 1u, static_cast<std::uint32_t>(kPeriod))) {
                    const std::uint32_t reportedClapLatency = inst.getReportedLatencySamples();

                    // Verify syncClapPluginLatency against a reference channel with higher latency
                    LatencyCompensator clapSyncComp(2);
                    const std::size_t refLatency = static_cast<std::size_t>(reportedClapLatency) + 24u;
                    clapSyncComp.setReportedLatency(1, refLatency);
                    const std::size_t syncedClapLatency = clapSyncComp.syncClapPluginLatency(0, inst);

                    if (syncedClapLatency != static_cast<std::size_t>(reportedClapLatency) ||
                        clapSyncComp.reportedLatency(0) != static_cast<std::size_t>(reportedClapLatency) ||
                        clapSyncComp.maxLatencySamples() != refLatency ||
                        clapSyncComp.compensationDelay(0) != 24u ||
                        clapSyncComp.compensationDelay(1) != 0u) {
                        std::cerr << "syncClapPluginLatency calculation/auto-prepare mismatch!\n";
                        inst.deactivate();
                        cleanupTestArtifacts(tempArtifacts);
                        return 1;
                    }

                    std::vector<float> ch0L(64, 0.0f), ch0R(64, 0.0f);
                    std::vector<float> ch1L(64, 0.0f), ch1R(64, 0.0f);
                    ch0L[0] = 1.0f;
                    ch0R[0] = 1.0f;
                    ch1L[0] = 1.0f;
                    ch1R[0] = 1.0f;
                    clapSyncComp.compensateChannel(0, ch0L, ch0R);
                    clapSyncComp.compensateChannel(1, ch1L, ch1R);

                    if (!approxEqual(ch0L[0], 0.0f) ||
                        !approxEqual(ch0L[24], 1.0f) ||
                        !approxEqual(ch1L[0], 1.0f)) {
                        std::cerr << "syncClapPluginLatency audio alignment mismatch!\n";
                        inst.deactivate();
                        cleanupTestArtifacts(tempArtifacts);
                        return 1;
                    }

                    std::cout << "CLAP syncClapPluginLatency check (reported="
                              << reportedClapLatency << ", alignedDelay=24) passed!\n";

                    const bool started = inst.startProcessing();

                    // 1. Plain stereo processing block
                    std::vector<float> testL(64, 0.0f);
                    std::vector<float> testR(64, 0.0f);
                    testL[0] = 0.25f;
                    testR[0] = 0.25f;
                    if (!inst.processStereo(testL, testR, 0)) {
                        std::cerr << "CLAP processStereo basic block failed!\n";
                        if (started) inst.stopProcessing();
                        inst.deactivate();
                        cleanupTestArtifacts(tempArtifacts);
                        return 1;
                    }

                    // 2. MIDI NoteOn/NoteOff + Transport + Parameter/Automation event block check
                    Transport clapTransport;
                    clapTransport.setBpm(128.0);
                    clapTransport.setTimeSignature(4, 4);
                    clapTransport.setPpq(960);
                    clapTransport.play();

                    MidiClip noteTestClip{0.0, 0.0};
                    noteTestClip.addNote(MidiNote{
                        .pitch = 60,
                        .velocity = 110,
                        .channel = 0,
                        .startBeat = 0.0,
                        .durationBeats = 0.125
                    });

                    clap_id liveParamId = CLAP_INVALID_ID;
                    double liveParamDefault = 0.0;
                    const bool hasLiveParam = inst.tryGetFirstParam(liveParamId, liveParamDefault);

                    AutomationLane modLane("live_param", static_cast<float>(liveParamDefault));
                    if (hasLiveParam) {
                        modLane.addOrSetPoint(256, static_cast<float>(liveParamDefault));
                    }

                    std::array<MidiEvent, 32> scheduledNotes{};
                    std::array<ClapParamEvent, 32> blockParams{};
                    std::vector<float> midiL(kPeriod, 0.0f);
                    std::vector<float> midiR(kPeriod, 0.0f);
                    std::int64_t steadySample = 64;
                    float midiPeak = 0.0f;

                    for (int blockIdx = 0; blockIdx < 4; ++blockIdx) {
                        std::fill(midiL.begin(), midiL.end(), 0.0f);
                        std::fill(midiR.begin(), midiR.end(), 0.0f);

                        const std::size_t blockStart = clapTransport.positionFrames();
                        const std::size_t noteCount = MidiClipScheduler::collectBlockEvents(
                            noteTestClip,
                            clapTransport,
                            blockStart,
                            kPeriod,
                            static_cast<double>(kSampleRate),
                            scheduledNotes
                        );

                        std::size_t paramCount = 0;
                        if (hasLiveParam) {
                            paramCount = appendAutomationToClapParams(
                                modLane,
                                blockStart,
                                kPeriod,
                                liveParamId,
                                blockParams
                            );
                            (void)inst.queueParamValue(liveParamId, liveParamDefault, 16u);
                        }

                        const bool ok = inst.processStereo(
                            midiL,
                            midiR,
                            steadySample,
                            std::span<const MidiEvent>(scheduledNotes.data(), noteCount),
                            &clapTransport,
                            blockStart,
                            std::span<const ClapParamEvent>(blockParams.data(), paramCount)
                        );
                        if (!ok) {
                            std::cerr << "CLAP processStereo with MIDI/Transport/Params failed on block "
                                      << blockIdx << "!\n";
                            if (started) inst.stopProcessing();
                            inst.deactivate();
                            cleanupTestArtifacts(tempArtifacts);
                            return 1;
                        }

                        for (std::size_t i = 0; i < kPeriod; ++i) {
                            midiPeak = std::max(midiPeak, std::fabs(midiL[i]));
                            midiPeak = std::max(midiPeak, std::fabs(midiR[i]));
                        }

                        clapTransport.advance(kPeriod);
                        steadySample += static_cast<std::int64_t>(kPeriod);
                    }

                    std::cout << "CLAP MIDI/Transport/Param test peak: " << midiPeak
                              << " (hasLiveParam=" << (hasLiveParam ? "yes" : "no") << ")\n";

                    // 3. MixerTrack & ReturnBus CLAP hosting check
                    clapTransport.stop();
                    clapTransport.play();
                    Mixer clapMixer;
                    clapMixer.prepare(kPeriod);
                    MixerTrack& clapTrack = clapMixer.addTrack("CLAP Instrument Track");
                    clapTrack.setGain(1.0f);
                    clapTrack.setPan(0.0f);
                    clapTrack.setClapPlugin(&inst);

                    ReturnBus& clapBus = clapMixer.returnBusAt(0);
                    clapBus.setGain(1.0f);
                    clapBus.setPan(0.0f);
                    clapBus.setMute(false);
                    clapBus.setClapPlugin(&inst);

                    std::vector<float> mixOutL(kPeriod, 0.0f);
                    std::vector<float> mixOutR(kPeriod, 0.0f);
                    float mixerClapPeak = 0.0f;

                    for (int blockIdx = 0; blockIdx < 4; ++blockIdx) {
                        const std::size_t blockStart = clapTransport.positionFrames();
                        const std::size_t noteCount = MidiClipScheduler::collectBlockEvents(
                            noteTestClip,
                            clapTransport,
                            blockStart,
                            kPeriod,
                            static_cast<double>(kSampleRate),
                            scheduledNotes
                        );

                        clapMixer.setBlockContext(
                            std::span<const MidiEvent>(scheduledNotes.data(), noteCount),
                            &clapTransport,
                            blockStart,
                            static_cast<std::int64_t>(blockStart)
                        );
                        clapMixer.renderMaster(blockStart, kPeriod, mixOutL, mixOutR);

                        for (std::size_t i = 0; i < kPeriod; ++i) {
                            mixerClapPeak = std::max(mixerClapPeak, std::fabs(mixOutL[i]));
                            mixerClapPeak = std::max(mixerClapPeak, std::fabs(mixOutR[i]));
                        }

                        clapTransport.advance(kPeriod);
                    }

                    clapMixer.clearBlockContext();
                    clapTrack.setClapPlugin(nullptr);
                    clapBus.setClapPlugin(nullptr);

                    if (!(mixerClapPeak > 0.0f)) {
                        std::cerr << "Mixer CLAP hosting produced zero peak audio!\n";
                        if (started) inst.stopProcessing();
                        inst.deactivate();
                        cleanupTestArtifacts(tempArtifacts);
                        return 1;
                    }
                    std::cout << "CLAP Mixer track/bus hosting peak: " << mixerClapPeak << '\n';

                    if (started) {
                        inst.stopProcessing();
                    }
                    inst.deactivate();
                }

                ClapPluginInstance movedInst(std::move(inst));
                (void)movedInst.isValid();
            }

            std::cout << "CLAP live plugin check (" << liveClapPath
                      << ", count=" << plugins.size() << ") passed!\n";
        } else {
            std::cout << "CLAP host lifecycle & error checks passed (no local .clap plugin found)!\n";
        }
    }

    // --- AudioEngine::buildUiSnapshot() Check ---
    {
        AudioConfig snapCfg{};
        AudioEngine snapEngine(snapCfg, kPeriod);

        Transport snapTransport;
        snapTransport.setBpm(140.0);
        snapTransport.setTimeSignature(4, 4);
        snapTransport.play();
        snapTransport.advance(kSampleRate); // 1.0 second -> at 140 BPM = 2.3333... beats, bar 1

        Mixer snapMixer;
        snapMixer.prepare(kPeriod);
        MixerTrack& snapTrack = snapMixer.addTrack("SnapshotTrack");
        snapTrack.setGain(0.5f); // ~ -6.0206 dB
        snapTrack.setPan(0.0f);
        snapTrack.setMute(false);
        snapTrack.setSolo(true);

        AudioClip snapClip{
            .data = &sineClip,
            .timelineStartFrame = 0,
            .sourceOffsetFrame = 0,
            .lengthFrames = std::min(kClipFrames, sineClip.frameCount())
        };
        snapTrack.track->addClip(snapClip);

        std::vector<float> snapOutL(kPeriod, 0.0f);
        std::vector<float> snapOutR(kPeriod, 0.0f);
        snapMixer.renderMaster(0, kPeriod, snapOutL, snapOutR);

        snapEngine.setTransport(&snapTransport);
        snapEngine.setMixer(&snapMixer);

        const aura::ui::UiSnapshot snap = snapEngine.buildUiSnapshot();
        const double expectedBeats = snapTransport.framesToBeats(
            snapTransport.positionFrames(),
            static_cast<double>(snapEngine.sampleRate())
        );
        const float expectedGainDb = 20.0f * std::log10(0.5f);

        if (!snap.playing ||
            !approxEqual(static_cast<float>(snap.bpm), 140.0f, 1e-4f) ||
            !approxEqual(static_cast<float>(snap.songPosBeats), static_cast<float>(expectedBeats), 1e-4f) ||
            snap.barNumber != 1 ||
            snap.trackCount != 1 ||
            !(snap.tracks[0].peakLeft > 0.0f) ||
            !(snap.tracks[0].peakRight > 0.0f) ||
            !approxEqual(snap.tracks[0].gainDb, expectedGainDb, 1e-3f) ||
            snap.tracks[0].muted != false ||
            snap.tracks[0].solo != true) {
            std::cerr << "buildUiSnapshot() check failed! bpm=" << snap.bpm
                      << " beats=" << snap.songPosBeats
                      << " bar=" << snap.barNumber
                      << " tracks=" << snap.trackCount
                      << " peakL=" << snap.tracks[0].peakLeft
                      << " gainDb=" << snap.tracks[0].gainDb << '\n';
            snapEngine.setMixer(nullptr);
            snapEngine.setTransport(nullptr);
            cleanupTestArtifacts(tempArtifacts);
            return 1;
        }

        snapEngine.setMixer(nullptr);
        snapEngine.setTransport(nullptr);
        std::cout << "AudioEngine::buildUiSnapshot() check passed!\n";
    }

    cleanupTestArtifacts(tempArtifacts);
    return 0;
}

#include "Metronome.hpp"
#include "MidiClip.hpp"
#include "Mixer.hpp"
#include "OfflineRenderer.hpp"
#include "PolySynth.hpp"
#include "ProjectSerializer.hpp"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>
#include <algorithm>
#include <cmath>

int main() {
    constexpr unsigned int kSampleRate = 48000;
    constexpr std::size_t kPeriod = 512;
    constexpr std::size_t kTotalFrames = kSampleRate * 2; // 2 seconds offline bounce
    const std::string bouncePath = "test_bounce.wav";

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

    return 0;
}

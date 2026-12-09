#include "Metronome.hpp"
#include "MidiClip.hpp"
#include "Mixer.hpp"
#include "OfflineRenderer.hpp"
#include "PolySynth.hpp"
#include "ProjectSerializer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <span>
#include <string>
#include <vector>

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
} // namespace

int main() {
    constexpr unsigned int kSampleRate = 48000;
    constexpr std::size_t kPeriod = 512;
    constexpr std::size_t kTotalFrames = kSampleRate * 2; // 2 seconds offline bounce
    const std::string bouncePath = "test_bounce.wav";
    const std::string sineWavPath = "test_aux_sine.wav";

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

    // Build a short non-zero stereo sine clip via WAV and loadFromWavFile
    constexpr std::size_t kClipFrames = kSampleRate / 4;
    if (!writeStereoSineWav(sineWavPath, kSampleRate, kClipFrames, 440.0, 0.5f)) {
        std::cerr << "Failed to write sine test WAV!\n";
        return 1;
    }
    const AudioClipData sineClip = AudioClipData::loadFromWavFile(
        sineWavPath,
        std::optional<std::uint32_t>{kSampleRate}
    );
    if (sineClip.empty() || sineClip.frameCount() == 0) {
        std::cerr << "Failed to load sine test WAV into AudioClipData!\n";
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
        return 1;
    }

    auxTrack.setGain(0.8f);
    routingMixer.resetAllPeaks();
    routingMixer.renderMaster(0, kPeriod, outL, outR);
    const float postFaderPeakAt08 = bus0.peakLeft();
    if (!(postFaderPeakAt08 > 0.0f)) {
        std::cerr << "Post-fader send at gain=0.8 failed to feed return bus!\n";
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
        return 1;
    }
    bus0.setMute(false);

    // 4. Out-of-range busIndex guard
    auxTrack.sendAt(1).configure(kMaxReturnBuses, 1.0f, true, true);
    routingMixer.renderMaster(0, kPeriod, outL, outR);
    std::cout << "Aux / Send Bus & Return Bus routing checks passed!\n";

    return 0;
}

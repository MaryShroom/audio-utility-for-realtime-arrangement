// Headless entry point: one audio track playing test_a.wav through the mixer. No UI.
#include "AudioEngine.hpp"
#include "Mixer.hpp"
#include "Transport.hpp"
#include "AudioClip.hpp"
#include "AuraVersion.hpp"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <thread>
#include <vector>
#include <exception>
#include <string>
#include <span>

namespace {

// Returns an empty clip instead of throwing, so a missing file does not end the program.
AudioClipData loadClipOrEmpty(const std::string& path) {
    try {
        return AudioClipData::loadFromWavFile(path);
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return {};
    }
}

struct HeadlessAudioContext {
    Transport* transport{nullptr};
    Mixer* mixer{nullptr};
    float* scratchL{nullptr};
    float* scratchR{nullptr};
    std::size_t scratchCap{0};
    unsigned int channels{2};
};

static void headlessAudioCallback(void* userData, float* interleavedSamples, snd_pcm_uframes_t frames) noexcept {
    auto* ctx = static_cast<HeadlessAudioContext*>(userData);
    if (!ctx || !interleavedSamples || frames == 0) return;

    const std::size_t totalSamples = static_cast<std::size_t>(frames) * ctx->channels;
    std::fill_n(interleavedSamples, totalSamples, 0.0f);

    if (!ctx->transport || !ctx->mixer || !ctx->transport->isPlaying()) return;

    const std::size_t n = std::min<std::size_t>(static_cast<std::size_t>(frames), ctx->scratchCap);
    const std::size_t startFrame = ctx->transport->advance(n);
    ctx->mixer->renderMaster(
        startFrame,
        n,
        std::span<float>(ctx->scratchL, n),
        std::span<float>(ctx->scratchR, n)
    );

    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t base = i * ctx->channels;
        interleavedSamples[base] = ctx->scratchL[i];
        if (ctx->channels > 1) {
            interleavedSamples[base + 1] = ctx->scratchR[i];
        }
    }
}

} // namespace
int main() {
    constexpr snd_pcm_uframes_t kPeriodFrames = 512;
    AudioConfig cfg{};
    AudioEngine engine(cfg, kPeriodFrames);

    Transport transport;
    transport.setBpm(120.0);
    transport.setTimeSignature(4, 4);
    transport.play();

    Mixer mixer;
    mixer.prepare(kPeriodFrames);
    MixerTrack& track1 = mixer.addTrack("Track 1");

    engine.setTransport(&transport);
    engine.setMixer(&mixer);

    const unsigned int channels = std::max(1u, engine.channels());
    std::vector<float> scratchL(kPeriodFrames, 0.0f);
    std::vector<float> scratchR(kPeriodFrames, 0.0f);

    const AudioClipData clipDataA = loadClipOrEmpty("test_a.wav");
    if (clipDataA.empty()) {
        std::cerr << "Failed to load test_a.wav or file is empty\n";
    } else {
        track1.track->addClip(AudioClip{
            .data = &clipDataA,
            .timelineStartFrame = 0,
            .sourceOffsetFrame = 0,
            .lengthFrames = clipDataA.frameCount()
        });
    }

    HeadlessAudioContext audioCtx{
        .transport = &transport,
        .mixer = &mixer,
        .scratchL = scratchL.data(),
        .scratchR = scratchR.data(),
        .scratchCap = std::min(scratchL.size(), scratchR.size()),
        .channels = channels,
    };
    engine.setCallback(&headlessAudioCallback, &audioCtx);

    std::cout << "AURA (headless) v" << aura::versionString() << '\n';

    engine.start();

    while (engine.isRunning()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    engine.stop();
    engine.setMixer(nullptr);
    engine.setTransport(nullptr);
    return 0;
}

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

    const AudioClipData clipDataA = AudioClipData::loadFromWavFile("test_a.wav");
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

    engine.setCallback([&](std::span<float> interleavedSamples, snd_pcm_uframes_t frames) {
        std::fill(interleavedSamples.begin(), interleavedSamples.end(), 0.0f);
        if (!transport.isPlaying()) return;

        const std::size_t n = std::min<std::size_t>(
            frames,
            std::min(scratchL.size(), scratchR.size())
        );
        const std::size_t startFrame = transport.advance(n);
        mixer.renderMaster(
            startFrame,
            n,
            std::span<float>(scratchL.data(), n),
            std::span<float>(scratchR.data(), n)
        );

        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t base = i * channels;
            interleavedSamples[base] = scratchL[i];
            if (channels > 1) {
                interleavedSamples[base + 1] = scratchR[i];
            }
        }
    });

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

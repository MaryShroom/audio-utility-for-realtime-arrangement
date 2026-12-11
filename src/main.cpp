#include "AudioEngine.hpp"
#include "Mixer.hpp"
#include "Transport.hpp"

#if defined(AURA_HAS_UI)
#include "ui/UiRenderer.hpp"
#include "ui/UiSnapshot.hpp"
#include "ui/UiWindow.hpp"

#include <SDL2/SDL.h>
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <vector>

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
    mixer.addTrack("Track 1");

    engine.setTransport(&transport);
    engine.setMixer(&mixer);

    const unsigned int channels = std::max(1u, engine.channels());
    std::vector<float> scratchL(kPeriodFrames, 0.0f);
    std::vector<float> scratchR(kPeriodFrames, 0.0f);

    std::atomic<float> gainDepth{0.25f};
    float smoothedGain = 0.25f;

    constexpr double kTwoPi = 6.28318530717958647692;
    const double sr = static_cast<double>(engine.sampleRate() > 0 ? engine.sampleRate() : 48000);
    const double phaseInc = (kTwoPi * 220.0) / sr;
    double phase = 0.0;

    engine.setMasterGain(1.25f);

    engine.setCallback([&](std::span<float> interleavedSamples, snd_pcm_uframes_t frames) {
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

        const float targetGain = std::clamp(gainDepth.load(std::memory_order_acquire), 0.0f, 1.0f);
        constexpr float kGainCoeff = 0.02f;

        for (std::size_t i = 0; i < n; ++i) {
            smoothedGain += (targetGain - smoothedGain) * kGainCoeff;

            float sample = 0.0f;
            if (transport.isPlaying()) {
                sample = static_cast<float>(std::sin(phase)) * smoothedGain;
                phase += phaseInc;
                if (phase >= kTwoPi) {
                    phase -= kTwoPi;
                }
            }
            const float outL = scratchL[i] + sample;
            const float outR = scratchR[i] + sample;
            const std::size_t base = i * channels;
            interleavedSamples[base] = outL;
            if (channels > 1) {
                interleavedSamples[base + 1] = outR;
            }
        }
    });

    engine.start();

#if defined(AURA_HAS_UI)
    aura::ui::SnapshotBridge bridge;
    aura::ui::UiWindow window(aura::ui::UiConfig{
        .title = "AURA",
        .width = 800,
        .height = 600,
        .targetFps = 60,
        .vsync = true,
    });
    aura::ui::UiRenderer renderer;

    if (!window.isValid()) {
        std::cerr << "Failed to initialize UI window\n";
        engine.stop();
        return 1;
    }

    while (window.isValid() && window.pollEvents(33)) {
        const std::uint64_t frameStartMs = SDL_GetTicks64();

        // Cycle gain smoothly over time so level changes are easy to observe
        const double tSec = static_cast<double>(frameStartMs) * 0.001;
        const float wave01 = static_cast<float>(0.5 + 0.5 * std::sin(tSec * 2.0));
        const float nextGain = 0.05f + 0.95f * wave01;
        gainDepth.store(nextGain, std::memory_order_release);

        bridge.publish(engine.buildUiSnapshot());
        const aura::ui::UiSnapshot snapshot = bridge.read();

        renderer.render(window, snapshot);
        window.endFrame();
        window.paceFrame(frameStartMs);
    }
#else
    while (engine.isRunning()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
#endif

    engine.stop();
    engine.setMixer(nullptr);
    engine.setTransport(nullptr);
    return 0;
}

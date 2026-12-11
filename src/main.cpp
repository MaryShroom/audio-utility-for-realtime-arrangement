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

        std::fill(interleavedSamples.begin(), interleavedSamples.end(), 0.0f);
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t base = i * channels;
            interleavedSamples[base] = scratchL[i];
            if (channels > 1) {
                interleavedSamples[base + 1] = scratchR[i];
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
        .targetFps = 30,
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

        bridge.publish(engine.buildUiSnapshot());
        const aura::ui::UiSnapshot snapshot = bridge.read();

        renderer.render(window, snapshot);
        window.endFrame();
        window.paceFrame(frameStartMs);
    }
#else
    while (engine.isRunning()) {
        SDL_Delay(50);
    }
#endif

    engine.stop();
    engine.setMixer(nullptr);
    engine.setTransport(nullptr);
    return 0;
}

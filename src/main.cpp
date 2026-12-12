#include "AudioEngine.hpp"
#include "Mixer.hpp"
#include "Transport.hpp"
#include "AudioClip.hpp"
#include "ui/Layout2D.hpp"

#if defined(AURA_HAS_UI)
#include "ui/UiRenderer.hpp"
#include "ui/UiSnapshot.hpp"
#include "ui/UiWindow.hpp"

#include "ui/TransportIndicator.hpp"
#include "ui/TimelineWidget.hpp"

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
    MixerTrack& track1 = mixer.addTrack("Track 1");

    engine.setTransport(&transport);
    engine.setMixer(&mixer);

    const unsigned int channels = std::max(1u, engine.channels());
    std::vector<float> scratchL(kPeriodFrames, 0.0f);
    std::vector<float> scratchR(kPeriodFrames, 0.0f);

std::atomic<float> gainDepth{0.25f};

    constexpr double kTwoPi = 6.28318530717958647692;
    const double sr = static_cast<double>(engine.sampleRate() > 0 ? engine.sampleRate() : 48000);

    const std::size_t clipFrames = static_cast<std::size_t>(sr) * 4;
    std::vector<float> testSamples(clipFrames * 2, 0.0f);
    for (std::size_t f = 0; f < clipFrames; ++f) {
        const float s = static_cast<float>(std::sin((kTwoPi * 220.0 * static_cast<double>(f)) / sr)) * 0.8f;
        testSamples[f * 2] = s;
        testSamples[f * 2 + 1] = s;
    }

    const AudioClipData clipData = AudioClipData::loadFromWavFile("test_a.wav");
    if (clipData.empty()) {
        std::cerr << "Failed to load test_a.wav or file is empty\n";
    } else {
        track1.track->addClip(AudioClip{
            .data = &clipData,
            .timelineStartFrame = 0,
            .sourceOffsetFrame = 0,
            .lengthFrames = clipData.frameCount()
        });
    }

    engine.setMasterGain(1.25f);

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

    bool scrubbingTimeline = false;
    std::uint64_t prevFrameMs = SDL_GetTicks64();
    while (window.isValid() && window.pollEvents(33)) {
        const std::uint64_t frameStartMs = SDL_GetTicks64();
        const double rawDtSec = (frameStartMs >= prevFrameMs)
            ? static_cast<double>(frameStartMs - prevFrameMs) * 0.001
            : 0.016;
        prevFrameMs = frameStartMs;
        const float dtSec = static_cast<float>(std::clamp(rawDtSec, 0.0, 0.1));

        aura::ui::MouseInputState mouse = window.mouseState();
        const aura::ui::MainLayout layout = aura::ui::computeMainLayout(
            std::max(1, window.drawableWidth()),
            std::max(1, window.drawableHeight()),
            true
        );

        const aura::ui::TransportButtonRects transportButtons =
            aura::ui::TransportIndicator::computeButtonRects(
                layout.transport,
                std::max(1, window.drawableWidth()),
                std::max(1, window.drawableHeight())
            );

        if (mouse.leftPressed) {
            if (aura::ui::pointInRect(transportButtons.play, mouse.x, mouse.y)) {
                transport.play();
                scrubbingTimeline = false;
            } else if (aura::ui::pointInRect(transportButtons.pause, mouse.x, mouse.y)) {
                transport.pause();
                scrubbingTimeline = false;
            } else if (aura::ui::pointInRect(transportButtons.stop, mouse.x, mouse.y)) {
                transport.stop();
                transport.seek(0);
                scrubbingTimeline = false;
            }
        }

        if (aura::ui::TimelineWidget::hasScrubStrip(layout.timeline)) {
            const aura::ui::RectPx scrubStrip = aura::ui::TimelineWidget::scrubStripRect(layout.timeline);

            if (mouse.leftPressed && aura::ui::pointInRect(scrubStrip, mouse.x, mouse.y)) {
                scrubbingTimeline = true;
            }
            if (!mouse.leftDown) {
                scrubbingTimeline = false;
            }

            if (scrubbingTimeline && mouse.leftDown) {
                constexpr double kMaxBeats = 128.0;
                const double targetBeat = aura::ui::computeScrubBeat(
                    scrubStrip,
                    mouse.x,
                    0.0f,
                    aura::ui::TimelineWidget::kBeatsPerPixel,
                    kMaxBeats
                );
                const double bpm = std::max(20.0, transport.bpm());
                const double samplesPerBeat = (sr * 60.0) / bpm;
                const std::size_t targetFrame = static_cast<std::size_t>(
                    std::max(0.0, targetBeat * samplesPerBeat)
                );
                transport.seek(targetFrame);
            }
        } else {
            scrubbingTimeline = false;
        }
        mouse.scrubbingTimeline = scrubbingTimeline;

        // Cycle gain smoothly over time so level changes are easy to observe
        const double tSec = static_cast<double>(frameStartMs) * 0.001;
        const float wave01 = static_cast<float>(0.5 + 0.5 * std::sin(tSec * 2.0));
        const float nextGain = 0.05f + 0.95f * wave01;
        gainDepth.store(nextGain, std::memory_order_release);
        track1.setGain(nextGain);

        const float decayFactor = std::pow(0.02f, dtSec);
        for (std::size_t i = 0; i < mixer.trackCount(); ++i) {
            mixer.trackAt(i).meter.decay(decayFactor);
        }

        bridge.publish(engine.buildUiSnapshot());
        const aura::ui::UiSnapshot snapshot = bridge.read();

        renderer.render(window, snapshot, mouse);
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

// Audio Utility for Realtime Arrangement
// Internal Libraries
#include "AudioEngine.hpp"
#include "AudioClipData.hpp"
#include "Mixer.hpp"
#include "Transport.hpp"

// CPP Libraries
#include <iostream>
#include <cstddef>
#include <stdexcept>
#include <vector>
#include <span>
#include <chrono>
#include <thread>

int main() {
    try {
        AudioConfig config{
            .deviceName = "default",
            .sampleRate = 48000,
            .channels = 2,
            .latencyUs = 50000
        };

        AudioEngine engine(config, 512);
        Transport transport;
        Mixer mixer;

        const std::size_t period = static_cast<std::size_t>(engine.periodFrames());
        mixer.prepare(period);

        // Load two test WAV files (ideally 48000 Hz)
        const AudioClipData clipDataA = AudioClipData::loadFromWavFile("test_a.wav");
        const AudioClipData clipDataB = AudioClipData::loadFromWavFile("test_b.wav");

        MixerTrack& trackA = mixer.addTrack("Track A");
        MixerTrack& trackB = mixer.addTrack("Track B");

        trackA.track->addClip(AudioClip{
            .data = &clipDataA,
            .timelineStartFrame = 0,
            .sourceOffsetFrame = 0,
            .lengthFrames = clipDataA.frameCount()
        });

        trackB.track->addClip(AudioClip{
            .data = &clipDataB,
            .timelineStartFrame = 0,
            .sourceOffsetFrame = 0,
            .lengthFrames = clipDataB.frameCount()
        });

        std::vector<float> masterLeft(period, 0.0f);
        std::vector<float> masterRight(period, 0.0f);

        engine.setCallback([&](std::span<float> interleavedSamples, snd_pcm_uframes_t frames) {
            const std::size_t nFrames = static_cast<std::size_t>(frames);
            if (engine.channels() != 2 || nFrames > period || interleavedSamples.size() < nFrames * 2) {
                return;
            }

            const std::size_t framePos = transport.isPlaying()
                ? transport.advance(nFrames)
                : transport.positionFrames();

            std::span<float> leftSpan(masterLeft.data(), nFrames);
            std::span<float> rightSpan(masterRight.data(), nFrames);

            mixer.renderMaster(framePos, nFrames, leftSpan, rightSpan);

            for (std::size_t i = 0; i < nFrames; ++i) {
                interleavedSamples[i * 2] = leftSpan[i];
                interleavedSamples[i * 2 + 1] = rightSpan[i];
            }
        });

        transport.play();
        engine.start();

        std::cout << "1. Center pan, both tracks active...\n";
        trackA.setPan(0.0f);
        trackB.setPan(0.0f);
        std::this_thread::sleep_for(std::chrono::seconds(2));

        std::cout << "2. Pan Track A hard left (-1.0) and Track B hard right (+1.0)...\n";
        trackA.setPan(-1.0f);
        trackB.setPan(1.0f);
        std::this_thread::sleep_for(std::chrono::seconds(2));

        std::cout << "3. Solo Track A only...\n";
        trackA.setSolo(true);
        std::this_thread::sleep_for(std::chrono::seconds(2));

        std::cout << "4. Unsolo Track A, mute Track B, adjust Track A gain to 0.35...\n";
        trackA.setSolo(false);
        trackB.setMute(true);
        trackA.setGain(0.35f);
        std::this_thread::sleep_for(std::chrono::seconds(2));

        std::cout << "5. Stop transport...\n";
        transport.stop();
        std::this_thread::sleep_for(std::chrono::seconds(1));

        engine.stop();
        if (const int err = engine.lastError(); err < 0) {
            std::cerr << "Audio engine error: " << snd_strerror(err) << '\n';
        }

        std::cout << "Mixer test finished cleanly.\n";
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << "\n";
        return 1;
    }

    return 0;
}

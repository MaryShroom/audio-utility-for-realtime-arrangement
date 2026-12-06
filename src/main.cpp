// Audio Utility for Realtime Arrangement
// Internal Libraries
#include "AudioEngine.hpp"
#include "Oscillator.hpp"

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
        // Audio configuration
        AudioConfig config{
            .deviceName = "default",
            .sampleRate = 48000,
            .channels = 2,
            .latencyUs = 50000
        };

        AudioEngine engine(config, 512);
        Oscillator osc(440.0f, static_cast<float>(engine.sampleRate()), 0.2f, Waveform::Sawtooth);

        const unsigned int channels = engine.channels();
        std::vector<float> monoScratch(engine.periodFrames(), 0.0f);

        engine.setCallback([&](std::span<float> interleavedSamples, snd_pcm_uframes_t frames) {
            if (channels == 0 || frames > interleavedSamples.size() / channels) return;

            std::span<float> monoSlice(monoScratch.data(), frames);
            osc.fillBuffer(monoSlice);

            // Copy mono samples into interleaved stereo channels
            for (snd_pcm_uframes_t frame = 0; frame < frames; ++frame) {
                const float sample = monoSlice[frame];
                for (unsigned int ch = 0; ch < channels; ++ch)
                    interleavedSamples[static_cast<std::size_t>(frame) * channels + ch] = sample;
            }
        });

        std::cout << "Playing 440 hz sawtooth wave on audio engine thread...\n";
        engine.start();

        std::this_thread::sleep_for(std::chrono::seconds(2));

        std::cout << "Playing 660 hz triangle wave on audio engine thread...\n";
        osc.setFreq(660.0f);
        osc.setWaveform(Waveform::Triangle);
        std::this_thread::sleep_for(std::chrono::seconds(2));

        std::cout << "Low volume...\n";
        engine.setMasterGain(0.4f);
        std::this_thread::sleep_for(std::chrono::seconds(2));

        std::cout << "Muted...\n";
        engine.setMuted(true);
        std::this_thread::sleep_for(std::chrono::seconds(2));

        std::cout << "Unmuted with full volume...\n";
        engine.setMuted(false);
        engine.setMasterGain(1.0f);
        std::this_thread::sleep_for(std::chrono::seconds(2));

        engine.stop();
        if (const int err = engine.lastError(); err < 0)
            std::cerr << "Audio engine error: " << snd_strerror(err) << '\n';

        std::cout << "Closed cleanly.\n";
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << "\n";
        return 1;
    }

    return 0;
}

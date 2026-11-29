// Audio Utility for Realtime Arrangement
// Internal Libraries
#include "AlsaOutput.hpp"
#include "SineOscillator.hpp"

// CPP Libraries
#include <iostream>
#include <cstddef>
#include <stdexcept>
#include <vector>
#include <algorithm>
#include <cerrno>
#include <span>

int main() {
    try {
        // Audio configuration
        AudioConfig config{
            .deviceName = "default",
            .sampleRate = 48000,
            .channels = 2,
            .latencyUs = 50000
        };

        AlsaOutput audioOut(config);
        SineOscillator osc(440.0f, static_cast<float>(audioOut.sampleRate()), 0.2f);

        constexpr snd_pcm_uframes_t periodFrames = 512;
        constexpr float durationSeconds = 2.0f;

        const unsigned int channels = audioOut.channels();
        std::vector<float> monoBuffer(periodFrames, 0.0f);
        std::vector<float> interleavedBuffer(static_cast<std::size_t>(periodFrames) * channels, 0.0f);

        const std::size_t totalFrames = static_cast<std::size_t>(durationSeconds * static_cast<float>(audioOut.sampleRate()));
        std::size_t framesWritten = 0;

        std::cout << "Playing 400 hz sine wave...\n";

        // Audio synthesis & playback loop
        while (framesWritten < totalFrames) {
            const std::size_t remainingFrames = totalFrames - framesWritten;
            const auto framesToWrite = static_cast<snd_pcm_uframes_t>(std::min<std::size_t>(periodFrames, remainingFrames));

            std::span<float> activeMono(monoBuffer.data(), framesToWrite);
            osc.fillBuffer(activeMono);

            // Copy mono samples into interleaved stereo channels
            for (snd_pcm_uframes_t frame = 0; frame < framesToWrite; ++frame) {
                const float s = activeMono[frame];
                for (unsigned int ch = 0; ch < audioOut.channels(); ++ch)
                    interleavedBuffer[static_cast<std::size_t>(frame) * channels + ch] = s;
            }

            // Write audio frames to ALSA
            const snd_pcm_sframes_t result = audioOut.writeFrames(interleavedBuffer, framesToWrite);
            if (result == -EPIPE) {
                // Buffer underrun occured. recover and keep going
                std::cerr << "ALSA underrun (-EPIPE), recovering...\n";
                const int recErr = audioOut.recoverUnderrun();
                if (recErr < 0) {
                    std::cerr << "ALSA prepare failed: " << snd_strerror(recErr) << "\n";
                    break;
                }
            } else if (result == -ESTRPIPE) {
                std::cerr << "ALSA stream suspended (-ESTRPIPE), recovering...\n";
                const int recErr = audioOut.recoverSuspended();
                if (recErr < 0) {
                    std::cerr << "ALSA resume/prepare failed: " << snd_strerror(recErr) << "\n";
                    break;
                }
            } else if (result < 0) {
                std::cerr << "ALSA write error: " << snd_strerror(static_cast<int>(result)) << "\n";
                break;
            } else {
                framesWritten += static_cast<std::size_t>(result);
            }
        }

        // Drain remaining buffered audio and cleanup
        const int drainErr = audioOut.drain();
        if (drainErr < 0) std::cerr << "ALSA drain warning: " << snd_strerror(drainErr) << "\n";
        std::cout << "Closed cleanly.\n";
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << "\n";
        return 1;
    }

    return 0;
}

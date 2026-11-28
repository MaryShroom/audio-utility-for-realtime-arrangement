// Audio Utility for Realtime Arrangement
// External Libraries
#include <alsa/asoundlib.h>

// Internal Libraries
#include "AlsaOutput.hpp"
#include "SineOscillator.hpp"

// CPP Libraries
#include <iostream>
#include <cstddef>
#include <stdexcept>
#include <vector>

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

        std::vector<float> monoBuffer(periodFrames, 0.0f);
        std::vector<float> interleavedBuffer(periodFrames * audioOut.channels(), 0.0f);

        const std::size_t totalFrames = static_cast<std::size_t>(durationSeconds * audioOut.sampleRate());
        std::size_t framesWritten = 0;

        std::cout << "Playing 400 hz sine wave...\n";

        // Audio synthesis & playback loop
        while (framesWritten < totalFrames) {
            osc.fillBuffer(monoBuffer);

            // Copy mono samples into interleaved stereo channels
            for (snd_pcm_uframes_t frame = 0; frame < periodFrames; ++frame) {
                const float s = monoBuffer[frame];
                for (unsigned int ch = 0; ch < audioOut.channels(); ++ch)
                    interleavedBuffer[frame * audioOut.channels() + ch] = s;
            }

            // Write audio frames to ALSA
            snd_pcm_sframes_t result = audioOut.writeFrames(interleavedBuffer, periodFrames);
            if (result == -EPIPE) {
                // Buffer underrun occured. recover and keep going
                std::cerr << "ALSA underrun (-EPIPE), recovering...\n";
                audioOut.recoverUnderrun();
            } else if (result < 0) {
                std::cerr << "ALSA write error: " << snd_strerror(static_cast<int>(result)) << "\n";
                break;
            } else {
                framesWritten += static_cast<std::size_t>(result);
            }
        }

        // Drain remaining buffered audio and cleanup
        audioOut.drain();
        std::cout << "Closed cleanly.\n";
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << "\n";
        return 1;
    }

    return 0;
}

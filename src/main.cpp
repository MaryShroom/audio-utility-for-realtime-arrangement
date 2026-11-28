// Audio Utility for Realtime Arrangement
// External Libraries
#include <alsa/asoundlib.h>

// Internal Libraries
#include "AlsaOutput.hpp"
#include "SineOscillator.hpp"

// CPP Libraries
#include <iostream>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

// Simplify
using std::cout, std::cerr;
using std::size_t, std::sin, std::clamp;
using std::numbers::pi_v;

int main() {
    // Audio configuration
    const char* deviceName = "default";
    constexpr unsigned int sampleRate = 48000;
    constexpr unsigned int channels = 2; // 1 for mono, 2 for stereo
    constexpr snd_pcm_uframes_t periodFrames = 512; // Frames per audio chunk
    constexpr float frequency = 440.0f; // A4 note sits at 440.0hz
    constexpr float gain = 0.2f; // 20% gain or volume
    constexpr float durationSeconds = 2.0f;

    // Open ALSA PCM playback device
    snd_pcm_t* pcmHandle = nullptr;
    int err = snd_pcm_open(&pcmHandle, deviceName, SND_PCM_STREAM_PLAYBACK, 0);
    if (err < 0) {
        cerr << "Failed to open ALSA device: " << snd_strerror(err) << "\n" ;
        return 1;
    }

    // Configure hardware/software parameters
    unsigned int actualRate = sampleRate;
    err = snd_pcm_set_params(
        pcmHandle,
        SND_PCM_FORMAT_FLOAT_LE,
        SND_PCM_ACCESS_RW_INTERLEAVED,
        channels,
        actualRate,
        1, // 1 for true for allowing ALSA to resampling
        50000 // Overall latency in microseconds, 50000 microseconds = 50 milliseconds
    );
    if (err < 0) {
        cerr << "Failed to set ALSA params: " << snd_strerror(err) << "\n" ;
        snd_pcm_close(pcmHandle);
        return 1;
    };

    // Allocate interleaved stereo buffer (frames times channels)
    std::vector<float> buffer(periodFrames * channels, 0.0f);

    float phase = 0.0f;
    constexpr float twoPi = 2.0f * pi_v<float>;
    const float phaseIncrement = (twoPi * frequency) / static_cast<float>(actualRate);

    const size_t totalFrames = static_cast<size_t>(durationSeconds * actualRate);
    size_t framesWritten = 0;

    cout << "Playing 400 hz sine wave...\n";

    // Audio synthesis & playback loop
    while (framesWritten < totalFrames) {
        for (snd_pcm_uframes_t frame = 0; frame < periodFrames; ++frame) {
            float sample = sin(phase) * gain;
            sample = std::clamp(sample, -1.0f, 1.0f); // Clipping protection

            buffer[frame * channels + 0] = sample;
            buffer[frame * channels + 1] = sample;

            phase += phaseIncrement;
            if (phase >= twoPi) phase -= twoPi; // Wrap phase so float precision stays accurate
        }

        // Write audio frames to ALSA
        snd_pcm_sframes_t result = snd_pcm_writei(pcmHandle, buffer.data(), periodFrames);
        if (result == -EPIPE) {
            // Buffer underrun occured. recover and keep going
            cerr << "ALSA underrun (-EPIPE), recovering...\n";
            snd_pcm_prepare(pcmHandle);
        } else if (result < 0) {
            cerr << "ALSA write error: " << snd_strerror(static_cast<int>(result)) << "\n";
            break;
        } else {
            framesWritten += static_cast<size_t>(result);
        }
    }

    // Drain remaining buffered audio and cleanup
    snd_pcm_drain(pcmHandle);
    snd_pcm_close(pcmHandle);

    cout << "Closed cleanly.\n";
    return 0;
}

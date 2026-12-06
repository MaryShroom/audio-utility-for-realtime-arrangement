// // Audio Utility for Realtime Arrangement
// // Internal Libraries
// #include "AudioEngine.hpp"
// #include "AudioClipData.hpp"
// #include "Mixer.hpp"
// #include "Transport.hpp"
//
// // Effects
// #include "effects/OnePoleFilter.hpp"
// #include "effects/StereoDelay.hpp"
//
// // CPP Libraries
// #include <iostream>
// #include <cstddef>
// #include <stdexcept>
// #include <vector>
// #include <span>
// #include <chrono>
// #include <thread>
//
// namespace {
// void printMeters(const char* label, const Mixer& mixer, const MixerTrack& trackA, const MixerTrack& trackB) {
//     std::cout << "[" << label << "] "
//               << "Track A L/R: " << trackA.peakLeft() << "/" << trackA.peakRight() << " | "
//               << "Track B L/R: " << trackB.peakLeft() << "/" << trackB.peakRight() << " | "
//               << "Master L/R: " << mixer.masterPeakLeft() << "/" << mixer.masterPeakRight() << '\n';
// }
// } // namespace
//
// int main() {
//     try {
//         AudioConfig config{
//             .deviceName = "default",
//             .sampleRate = 48000,
//             .channels = 2,
//             .latencyUs = 50000
//         };
//
//         AudioEngine engine(config, 512);
//         Transport transport;
//         Mixer mixer;
//
//         const std::size_t period = static_cast<std::size_t>(engine.periodFrames());
//         const double sampleRate = static_cast<double>(engine.sampleRate());
//         mixer.prepare(period);
//
//         OnePoleFilter filterA;
//         filterA.prepare(sampleRate, period);
//         filterA.setMode(FilterMode::LowPass);
//         filterA.setCutoffHz(1200.0f);
//
//         StereoDelay masterDelay(2.0f);
//         masterDelay.prepare(sampleRate, period);
//         masterDelay.setDelayMs(220.0f);
//         masterDelay.setFeedback(0.35f);
//         masterDelay.setMix(0.30f);
//
//         const AudioClipData clipDataA = AudioClipData::loadFromWavFile("test_a.wav", engine.sampleRate());
//         const AudioClipData clipDataB = AudioClipData::loadFromWavFile("test_b.wav", engine.sampleRate());
//
//         MixerTrack& trackA = mixer.addTrack("Track A");
//         MixerTrack& trackB = mixer.addTrack("Track B");
//
//         trackA.track->addClip(AudioClip{
//             .data = &clipDataA,
//             .timelineStartFrame = 0,
//             .sourceOffsetFrame = 0,
//             .lengthFrames = clipDataA.frameCount()
//         });
//
//         trackB.track->addClip(AudioClip{
//             .data = &clipDataB,
//             .timelineStartFrame = 0,
//             .sourceOffsetFrame = 0,
//             .lengthFrames = clipDataB.frameCount()
//         });
//
//         std::vector<float> masterLeft(period, 0.0f);
//         std::vector<float> masterRight(period, 0.0f);
//
//         engine.setCallback([&](std::span<float> interleavedSamples, snd_pcm_uframes_t frames) {
//             const std::size_t nFrames = static_cast<std::size_t>(frames);
//             if (engine.channels() != 2 || nFrames > period || interleavedSamples.size() < nFrames * 2) {
//                 return;
//             }
//
//             const std::size_t framePos = transport.isPlaying()
//                 ? transport.advance(nFrames)
//                 : transport.positionFrames();
//
//             std::span<float> leftSpan(masterLeft.data(), nFrames);
//             std::span<float> rightSpan(masterRight.data(), nFrames);
//
//             // Render mixer bus (includes per-track gain/pan/mute/solo & peak meters)
//             mixer.renderMaster(framePos, nFrames, leftSpan, rightSpan);
//
//             // Apply filter and master stereo delay in-place
//             filterA.process(leftSpan, rightSpan);
//             masterDelay.process(leftSpan, rightSpan);
//
//             for (std::size_t i = 0; i < nFrames; ++i) {
//                 interleavedSamples[i * 2] = leftSpan[i];
//                 interleavedSamples[i * 2 + 1] = rightSpan[i];
//             }
//         });
//
//         transport.play();
//         engine.start();
//
//         mixer.resetAllPeaks();
//         std::cout << "1. Center pan + LPF (1200 Hz) + StereoDelay...\n";
//         trackA.setPan(0.0f);
//         trackB.setPan(0.0f);
//         std::this_thread::sleep_for(std::chrono::seconds(2));
//         printMeters("Stage 1", mixer, trackA, trackB);
//
//         mixer.resetAllPeaks();
//         std::cout << "2. Pan A left / B right + switch LPF to HPF (800 Hz)...\n";
//         trackA.setPan(-1.0f);
//         trackB.setPan(1.0f);
//         filterA.setMode(FilterMode::HighPass);
//         filterA.setCutoffHz(800.0f);
//         std::this_thread::sleep_for(std::chrono::seconds(2));
//         printMeters("Stage 2", mixer, trackA, trackB);
//
//         mixer.resetAllPeaks();
//         std::cout << "3. Solo Track A + increase delay feedback/mix...\n";
//         trackA.setSolo(true);
//         masterDelay.setFeedback(0.55f);
//         masterDelay.setMix(0.45f);
//         std::this_thread::sleep_for(std::chrono::seconds(2));
//         printMeters("Stage 3", mixer, trackA, trackB);
//
//         mixer.resetAllPeaks();
//         std::cout << "4. Unsolo A, mute B, lower Track A gain to 0.35...\n";
//         trackA.setSolo(false);
//         trackB.setMute(true);
//         trackA.setGain(0.35f);
//         std::this_thread::sleep_for(std::chrono::seconds(2));
//         printMeters("Stage 4", mixer, trackA, trackB);
//
//         std::cout << "5. Stop transport and reset effect states...\n";
//         engine.stop();
//         transport.stop();
//         filterA.reset();
//         masterDelay.reset();
//         std::this_thread::sleep_for(std::chrono::seconds(1));
//
//         if (const int err = engine.lastError(); err < 0) {
//             std::cerr << "Audio engine error: " << snd_strerror(err) << '\n';
//         }
//
//         std::cout << "Full integration test finished cleanly.\n";
//     } catch (const std::exception& ex) {
//         std::cerr << "Error: " << ex.what() << "\n";
//         return 1;
//     }
//
//     return 0;
// }

#include "AudioEngine.hpp"
#include "MidiInput.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <iostream>
#include <span>
#include <thread>

int main() {
    AudioConfig config{
        .deviceName = "default",
        .sampleRate = 48000,
        .channels = 2,
        .latencyUs = 50000
    };

    AudioEngine engine(config, 512);
    MidiInput midiInput;

    if (!midiInput.open("AURA MIDI Test", "Input")) {
        std::cerr << "Failed to open ALSA MIDI input port.\n";
        return 1;
    }

    std::atomic<std::size_t> noteOnCount{0};
    std::atomic<std::size_t> noteOffCount{0};
    std::atomic<std::size_t> ccCount{0};

    const std::size_t period = static_cast<std::size_t>(engine.periodFrames());

    engine.setCallback([&](std::span<float> interleavedSamples, snd_pcm_uframes_t frames) {
        const std::size_t nFrames = static_cast<std::size_t>(frames);
        if (engine.channels() != 2 || nFrames > period || interleavedSamples.size() < nFrames * 2) {
            return;
        }

        // Keep output silent while testing MIDI ingestion
        for (std::size_t i = 0; i < nFrames * 2; ++i) {
            interleavedSamples[i] = 0.0f;
        }

        MidiEvent ev{};
        while (midiInput.popEvent(ev)) {
            switch (ev.type) {
                case MidiEventType::NoteOn:
                    noteOnCount.fetch_add(1, std::memory_order_relaxed);
                    break;
                case MidiEventType::NoteOff:
                    noteOffCount.fetch_add(1, std::memory_order_relaxed);
                    break;
                case MidiEventType::ControlChange:
                    ccCount.fetch_add(1, std::memory_order_relaxed);
                    break;
            }
        }
    });

    engine.start();
    std::cout << "AURA MIDI port open. Send Note On/Off and CC events for 10 seconds...\n";

    for (int i = 0; i < 10; ++i) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        std::cout << "t=" << (i + 1) << "s | "
                  << "NoteOn: " << noteOnCount.load(std::memory_order_relaxed) << ", "
                  << "NoteOff: " << noteOffCount.load(std::memory_order_relaxed) << ", "
                  << "CC: " << ccCount.load(std::memory_order_relaxed) << '\n';
    }

    engine.stop();
    midiInput.close();
    std::cout << "MIDI test finished cleanly.\n";
    return 0;
}

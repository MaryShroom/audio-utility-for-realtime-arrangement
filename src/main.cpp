// // Audio Utility for Realtime Arrangement
// // Internal Libraries
// #include "AudioEngine.hpp"
// #include "AudioClipData.hpp"
// #include "Mixer.hpp"
// #include "Transport.hpp"
// #include "MidiInput.hpp"
// #include "MidiClip.hpp"
// #include "PolySynth.hpp"
// #include "Metronome.hpp"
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
// #include <array>
// #include <algorithm>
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
//         constexpr std::size_t kMaxBlockEvents = 256;
//         const std::size_t period = static_cast<std::size_t>(engine.periodFrames());
//         const double sampleRate = static_cast<double>(engine.sampleRate());
//         mixer.prepare(period);
//
//         MidiInput midiInput;
//         midiInput.open("AURA MIDI", "Input");
//
//         MidiClip midiClip{0.0, 0.0};
//         midiClip.addNote(MidiNote{.pitch = 60, .velocity = 100, .channel = 0, .startBeat = 0.0, .durationBeats = 0.5});
//         midiClip.addNote(MidiNote{.pitch = 64, .velocity = 100, .channel = 0, .startBeat = 0.5, .durationBeats = 0.5});
//         midiClip.addNote(MidiNote{.pitch = 67, .velocity = 100, .channel = 0, .startBeat = 1.0, .durationBeats = 1.0});
//
//         PolySynth<16> synth;
//         synth.prepare(static_cast<double>(engine.sampleRate()));
//         synth.setWaveform(SynthWaveform::Sawtooth);
//         synth.setAdsr(0.008f, 0.08f, 0.7f, 0.15f);
//
//         Metronome metronome;
//         std::vector<float> clickMono(period, 0.0f);
//         metronome.prepare(sampleRate);
//
//         std::vector<float> synthMono(period, 0.0f);
//         std::array<MidiEvent, kMaxBlockEvents> blockEvents{};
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
//             const std::size_t blockStartFrame = transport.advance(nFrames);
//             std::size_t eventCount = 0;
//
//             // 1. Live MIDI input from ALSA sequencer queue
//             MidiEvent liveEv{};
//             while (eventCount < kMaxBlockEvents && midiInput.popEvent(liveEv)) {
//                 liveEv.sampleOffset = 0;
//                 blockEvents[eventCount++] = liveEv;
//             }
//
//             // 2. Sequenced MidiClip events for this block
//             if (eventCount < kMaxBlockEvents) {
//                 const std::size_t clipCount = MidiClipScheduler::collectBlockEvents(
//                     midiClip,
//                     transport,
//                     blockStartFrame,
//                     nFrames,
//                     static_cast<double>(engine.sampleRate()),
//                     std::span<MidiEvent>(blockEvents).subspan(eventCount)
//                 );
//                 eventCount += clipCount;
//             }
//
//             const auto activeEvents = std::span<MidiEvent>(blockEvents).subspan(0, eventCount);
//             if (eventCount > 1) {
//                 std::stable_sort(activeEvents.begin(), activeEvents.end(),
//                     [](const MidiEvent& a, const MidiEvent& b) noexcept {
//                         return a.sampleOffset < b.sampleOffset;
//                     });
//             }
//
//             // 3. Render synth mono block and copy to stereo output
//             synth.renderBlock(synthMono, nFrames, activeEvents);
//
//             mixer.renderMaster(blockStartFrame, nFrames, masterLeft, masterRight);
//
//             for (std::size_t i = 0; i < nFrames; ++i) {
//                 masterLeft[i] += synthMono[i];
//                 masterRight[i] += synthMono[i];
//             }
//
//             metronome.renderBlock(clickMono, transport, blockStartFrame, nFrames);
//             for (std::size_t i = 0; i < nFrames; ++i) {
//                 masterLeft[i] += clickMono[i];
//                 masterRight[i] += clickMono[i];
//             }
//
//             masterDelay.process(
//                 std::span<float>(masterLeft).first(nFrames),
//                 std::span<float>(masterRight).first(nFrames)
//             );
//
//             for (std::size_t i = 0; i < nFrames; ++i) {
//                 interleavedSamples[i * 2] = masterLeft[i];
//                 interleavedSamples[i * 2 + 1] = masterRight[i];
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
//         metronome.reset();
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
#include "Metronome.hpp"
#include "MidiClip.hpp"
#include "MidiInput.hpp"
#include "PolySynth.hpp"
#include "Transport.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <iostream>
#include <span>
#include <stdexcept>
#include <thread>
#include <vector>

int main() {
    try {
        AudioConfig config{
            .deviceName = "default",
            .sampleRate = 48000,
            .channels = 2,
            .latencyUs = 50000
        };

        AudioEngine engine(config, 512);
        const std::size_t period = static_cast<std::size_t>(engine.periodFrames());
        const double sampleRate = static_cast<double>(engine.sampleRate());

        Transport transport;
        transport.setBpm(120.0);
        transport.setTimeSignature(4, 4);
        transport.setPpq(960);

        MidiInput midiInput;
        if (!midiInput.open("AURA Phase3 MIDI", "Input")) {
            std::cerr << "Warning: could not open ALSA MIDI port; continuing with clip + metronome.\n";
        }

        // 2-bar (8-beat) test pattern at 120 BPM (4 seconds total)
        MidiClip clip{0.0, 0.0};
        clip.addNote(MidiNote{.pitch = 60, .velocity = 100, .channel = 0, .startBeat = 0.0, .durationBeats = 0.75}); // C4
        clip.addNote(MidiNote{.pitch = 64, .velocity = 95,  .channel = 0, .startBeat = 1.0, .durationBeats = 0.75}); // E4
        clip.addNote(MidiNote{.pitch = 67, .velocity = 100, .channel = 0, .startBeat = 2.0, .durationBeats = 0.75}); // G4
        clip.addNote(MidiNote{.pitch = 72, .velocity = 110, .channel = 0, .startBeat = 3.0, .durationBeats = 1.50}); // C5
        clip.addNote(MidiNote{.pitch = 67, .velocity = 90,  .channel = 0, .startBeat = 4.5, .durationBeats = 0.75}); // G4
        clip.addNote(MidiNote{.pitch = 64, .velocity = 90,  .channel = 0, .startBeat = 5.5, .durationBeats = 0.75}); // E4
        clip.addNote(MidiNote{.pitch = 60, .velocity = 105, .channel = 0, .startBeat = 6.5, .durationBeats = 1.50}); // C4

        PolySynth<16> synth;
        synth.prepare(sampleRate);
        synth.setWaveform(SynthWaveform::Triangle);
        synth.setAdsr(0.005f, 0.06f, 0.75f, 0.12f);
        synth.setMasterGain(0.25f);

        Metronome metronome;
        metronome.prepare(sampleRate);
        metronome.setEnabled(true);
        metronome.setGain(0.30f);

        constexpr std::size_t kMaxBlockEvents = 256;
        std::vector<float> synthMono(period, 0.0f);
        std::vector<float> clickMono(period, 0.0f);
        std::array<MidiEvent, kMaxBlockEvents> blockEvents{};

        std::atomic<std::size_t> liveMidiCount{0};

        engine.setCallback([&](std::span<float> interleavedSamples, snd_pcm_uframes_t frames) {
            const std::size_t nFrames = static_cast<std::size_t>(frames);
            if (engine.channels() != 2 || nFrames > period || interleavedSamples.size() < nFrames * 2) {
                return;
            }

            const std::size_t blockStartFrame = transport.advance(nFrames);
            std::size_t eventCount = 0;

            // 1. Drain live MIDI events from ALSA sequencer queue
            MidiEvent liveEv{};
            while (eventCount < kMaxBlockEvents && midiInput.popEvent(liveEv)) {
                liveEv.sampleOffset = 0;
                blockEvents[eventCount++] = liveEv;
                liveMidiCount.fetch_add(1, std::memory_order_relaxed);
            }

            // 2. Schedule MidiClip notes within this block's beat window
            if (eventCount < kMaxBlockEvents) {
                const std::size_t clipCount = MidiClipScheduler::collectBlockEvents(
                    clip,
                    transport,
                    blockStartFrame,
                    nFrames,
                    sampleRate,
                    std::span<MidiEvent>(blockEvents).subspan(eventCount)
                );
                eventCount += clipCount;
            }

            const auto activeEvents = std::span<MidiEvent>(blockEvents).subspan(0, eventCount);
            if (eventCount > 1) {
                std::stable_sort(activeEvents.begin(), activeEvents.end(),
                    [](const MidiEvent& a, const MidiEvent& b) noexcept {
                        return a.sampleOffset < b.sampleOffset;
                    });
            }

            // 3. Render synth + metronome and mix to stereo output
            synth.renderBlock(synthMono, nFrames, activeEvents);
            metronome.renderBlock(clickMono, transport, blockStartFrame, nFrames);

            for (std::size_t i = 0; i < nFrames; ++i) {
                const float outSample = std::clamp(synthMono[i] + clickMono[i], -1.0f, 1.0f);
                interleavedSamples[i * 2] = outSample;
                interleavedSamples[i * 2 + 1] = outSample;
            }
        });

        transport.play();
        engine.start();

        std::cout << "Phase 3 test running at " << transport.bpm() << " BPM ("
                  << transport.timeSignatureNumerator() << "/"
                  << transport.timeSignatureDenominator() << ", PPQ=" << transport.ppq() << ").\n"
                  << "Send live MIDI to 'AURA Phase3 MIDI:Input' or watch musical position for 8 seconds...\n";

        for (int sec = 1; sec <= 8; ++sec) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            const MusicalPosition pos = transport.positionAtFrames(transport.positionFrames(), sampleRate);
            std::cout << "t=" << sec << "s | "
                      << "Bar " << pos.bar << ", Beat " << pos.beatInBar
                      << " (totalBeats=" << pos.totalBeats
                      << ", ppq=" << pos.ppqTick << ") | "
                      << "LiveMIDI=" << liveMidiCount.load(std::memory_order_relaxed) << '\n';
        }

        engine.stop();
        transport.stop();
        metronome.reset();
        midiInput.close();

        if (const int err = engine.lastError(); err < 0) {
            std::cerr << "Audio engine error: " << snd_strerror(err) << '\n';
        }

        std::cout << "Phase 3 test finished cleanly.\n";
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << "\n";
        return 1;
    }

    return 0;
}

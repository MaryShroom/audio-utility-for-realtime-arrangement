#include "AudioCapture.hpp"
#include "AudioEngine.hpp"
#include "AudioRecorder.hpp"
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

        CaptureConfig captureConfig{
            .deviceName = "default",
            .sampleRate = config.sampleRate,
            .channels = config.channels,
            .latencyUs = config.latencyUs
        };

        AudioCapture capture(captureConfig, engine.periodFrames());
        WavRecorder recorder;
        const bool captureOpened = capture.open();
        if (!captureOpened) {
            std::cerr << "Warning: could not open ALSA capture device; skipping recording test.\n";
        }

        const std::size_t captureChannels = captureOpened ? static_cast<std::size_t>(capture.channels()) : 2;
        const std::size_t capturePeriod = captureOpened ? static_cast<std::size_t>(capture.periodFrames()) : period;
        std::vector<float> captureBuf(capturePeriod * captureChannels, 0.0f);

        constexpr std::size_t kMaxBlockEvents = 256;
        std::vector<float> synthMono(period, 0.0f);
        std::vector<float> clickMono(period, 0.0f);
        std::array<MidiEvent, kMaxBlockEvents> blockEvents{};

        std::atomic<std::size_t> liveMidiCount{0};
        std::atomic<bool> captureActive{false};
        std::jthread captureThread;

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

        if (captureOpened) {
            if (recorder.start("phase4_capture_test.wav", capture.sampleRate(), capture.channels())) {
                captureActive.store(true, std::memory_order_release);
                captureThread = std::jthread([&](std::stop_token st) {
                    while (!st.stop_requested() && captureActive.load(std::memory_order_acquire)) {
                        const std::size_t got = capture.readFrames(
                            captureBuf,
                            static_cast<snd_pcm_uframes_t>(capturePeriod)
                        );
                        if (got > 0) {
                            recorder.pushSamples(
                                std::span<const float>(captureBuf).first(got * captureChannels)
                            );
                        }
                    }
                });
            } else {
                std::cerr << "Warning: failed to start WavRecorder.\n";
            }
        }

        std::cout << "Phase 3 + Phase 4 capture test running at " << transport.bpm() << " BPM ("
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

        captureActive.store(false, std::memory_order_release);
        if (captureThread.joinable()) {
            captureThread.request_stop();
            captureThread.join();
        }
        recorder.stop();
        capture.close();

        if (captureOpened) {
            std::cout << "Recorded frames: " << recorder.recordedFrames()
                      << " | Dropped samples: " << recorder.droppedSamples() << '\n';
        }

        engine.stop();
        transport.stop();
        metronome.reset();
        midiInput.close();

        if (const int err = engine.lastError(); err < 0) {
            std::cerr << "Audio engine error: " << snd_strerror(err) << '\n';
        }

        std::cout << "Capture & playback test finished cleanly.\n";
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << "\n";
        return 1;
    }

    return 0;
}

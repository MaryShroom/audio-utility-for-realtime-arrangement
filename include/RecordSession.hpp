#pragma once

#include "AudioCapture.hpp"
#include "AudioRecorder.hpp"
#include "MonitorRing.hpp"
#include "ProgramCapture.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <vector>

// Which input channels the take uses. The file is always stereo: "left" and "right" copy that one channel to both sides.
enum class RecordInput { Stereo = 0, Left = 1, Right = 2 };

struct RecordConfig {
    std::string device{"default"};   // ALSA capture device (`capture_device=` in settings.conf), or "app:<program>" (see ProgramCapture)
    int programStream{-1};           // a program: the stream number to record, -1 = look the program up by name now
    std::string programCommand{"parec"};   // (a test puts a stand-in here)
    unsigned int sampleRate{48000};  // the project's rate: a device that gives another rate is refused
    RecordInput input{RecordInput::Stereo};
};

// One audio take: reads the input device on a thread of its own and writes a stereo float WAV through WavRecorder
// (a ring buffer and a writer thread, so disk speed never stalls the capture). Nothing here runs on the audio
// callback thread; the UI thread starts, stops and reads the numbers below.
class RecordSession {
public:
    static constexpr std::size_t kPeakFrames = 512;   // one waveform value per this many frames

    // After an overrun: how many frames the device should have given since the take began (`seconds` at `rate`)
    // but did not (`fed` = frames passed on so far). At least one period, at most 10 s (a clock that jumped).
    [[nodiscard]] static std::uint64_t framesLostInOverrun(double seconds, double rate, std::uint64_t fed, std::size_t period) noexcept {
        const double expected = seconds * rate - static_cast<double>(fed);
        const double lo = static_cast<double>(period);
        const double hi = rate * 10.0;
        return static_cast<std::uint64_t>(expected < lo ? lo : (expected > hi ? hi : expected));
    }

    // A program's sound arrives in bursts and not at all while it is silent or paused. Frames of silence to put in front
    // of a block of `got` frames that has just arrived, so the take keeps the timeline's time: the block should start
    // where the clock (`seconds` at `rate`) says, `fed` frames were passed on so far. 0 when the gap is under 150 ms.
    [[nodiscard]] static std::uint64_t silenceBeforeData(double seconds, double rate, std::uint64_t fed, std::size_t got) noexcept {
        const double gap = seconds * rate - static_cast<double>(got) - static_cast<double>(fed);
        if (gap < 0.15 * rate) return 0;
        return static_cast<std::uint64_t>(std::min(gap, rate * 3600.0));
    }

    // Another file fed by the same device: a second armed track on the same input (each takes its own channels).
    struct Follower {
        RecordSession* session{nullptr};
        std::string wavPath;
        RecordInput input{RecordInput::Stereo};
    };

    RecordSession() = default;
    ~RecordSession() { stop(); }
    RecordSession(const RecordSession&) = delete;
    RecordSession& operator=(const RecordSession&) = delete;

    // Opens the device and the file and starts reading. On failure returns false with a sentence in `error`.
    // `followers` also get everything the device gives (their own files, their own channel choice); stopping this
    // session stops them too, and their own numbers (frames, peaks, lost frames) work as if each had its own device.
    [[nodiscard]] bool start(const std::string& wavPath, const RecordConfig& config, std::string& error,
                             std::span<const Follower> followers = {});

    // A program as the input (see ProgramCapture): the same, with parec in place of an ALSA device.
    [[nodiscard]] bool startProgram(const std::string& wavPath, const RecordConfig& config, std::string& error,
                                    std::span<const Follower> followers);

    // Ends the take: waits for the thread, writes the rest of the ring to the file and fixes the WAV header.
    void stop() noexcept;

    [[nodiscard]] bool running() const noexcept { return running_.load(std::memory_order_acquire); }
    // The input stopped giving sound (the device went away): the take so far is in the file.
    [[nodiscard]] bool failed() const noexcept { return failed_.load(std::memory_order_acquire); }
    [[nodiscard]] unsigned int sampleRate() const noexcept { return sampleRate_; }
    // Frames read from the device so far (while running), or frames written to the file (after stop()).
    [[nodiscard]] std::uint64_t frames() const noexcept { return frames_.load(std::memory_order_acquire); }
    // Frames the file really holds, after stop().
    [[nodiscard]] std::uint64_t framesInFile() const noexcept { return wav_.recordedFrames(); }
    // Frames lost: the device overran before we read it, or the writer fell behind.
    [[nodiscard]] std::uint64_t lostFrames() const noexcept;
    // The loudest input sample (after the channel choice) since the last takePeaks(): the input level meter.
    [[nodiscard]] float peakLeft() const noexcept { return peakL_.load(std::memory_order_relaxed); }
    [[nodiscard]] float peakRight() const noexcept { return peakR_.load(std::memory_order_relaxed); }
    void takePeaks(float& left, float& right) noexcept {
        left = peakL_.exchange(0.0f, std::memory_order_relaxed);
        right = peakR_.exchange(0.0f, std::memory_order_relaxed);
    }
    // The frames counter (read by the audio thread at the moment the song starts after a count-in).
    [[nodiscard]] const std::atomic<std::uint64_t>& framesCounter() const noexcept { return frames_; }

    // Where the input is copied for monitoring (while the ring is enabled). Set before start(); must outlive the session.
    void setMonitorRing(MonitorRing* ring) noexcept { monitor_ = ring; }

    // Appends the waveform values from index `from` on to `out` (one per kPeakFrames frames, 0..1).
    void copyPeaksFrom(std::size_t from, std::vector<float>& out) const;

    // The part the thread repeats, public so a test can drive it without a sound card: opens the file only.
    [[nodiscard]] bool beginFileOnly(const std::string& wavPath, unsigned int sampleRate, RecordInput input);
    // Same, and the followers' files too (a test drives feed() itself).
    [[nodiscard]] bool beginFiles(const std::string& wavPath, unsigned int sampleRate, RecordInput input,
                                  std::span<const Follower> followers, std::string& error);
    // `in` holds `frames` frames of `deviceChannels` interleaved channels.
    void feed(std::span<const float> in, std::size_t frames, unsigned int deviceChannels) noexcept;

private:
    void threadLoop(std::stop_token st) noexcept;

    MonitorRing* monitor_{nullptr};
    std::unique_ptr<AudioCapture> capture_;
    std::unique_ptr<ProgramCapture> program_;   // instead of capture_ when the device is a program
    WavRecorder wav_;
    std::jthread thread_;
    std::vector<RecordSession*> followers_;   // set before the thread starts, cleared after it ended
    RecordInput input_{RecordInput::Stereo};
    unsigned int sampleRate_{48000};

    std::atomic<bool> running_{false};
    std::atomic<bool> failed_{false};
    std::atomic<std::uint64_t> frames_{0};
    std::atomic<std::uint64_t> overrunFrames_{0};
    std::atomic<float> peakL_{0.0f};
    std::atomic<float> peakR_{0.0f};

    mutable std::mutex peakMutex_;
    std::vector<float> peaks_;   // (the capture thread appends, the UI thread copies; held for a moment only)
    float peakAcc_{0.0f};        // capture thread only
    std::size_t peakAccFrames_{0};
};

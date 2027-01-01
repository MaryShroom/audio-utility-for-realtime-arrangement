#pragma once

// Song clock: controlled from the UI thread, advanced by the audio thread. Position is in frames.

#include <atomic>
#include <cstddef>
#include <cstdint>

enum class TransportState : uint8_t {
    Stopped = 0,
    Playing = 1,
    Paused = 2
};

struct MusicalPosition {
    std::size_t bar{1};
    double beatInBar{1.0};
    double totalBeats{0.0};
    std::int64_t ppqTick{0};
};

class Transport {
public:
    static constexpr int kDefaultPpq = 960;

    Transport() = default;

    void play() noexcept;
    void pause() noexcept;
    void stop() noexcept;
    void seek(std::size_t frame) noexcept;

    // Called from the real-time audio thread; never allocates or locks.
    std::size_t advance(std::size_t frames) noexcept;

    // One piece of an audio block that is contiguous on the timeline.
    struct Segment {
        std::size_t start{0};    // timeline frame where the piece begins
        std::size_t frames{0};
    };
    static constexpr std::size_t kMaxSegments = 16;
    static constexpr std::size_t kMinLoopFrames = 512;

    // Like advance(), but wraps at the loop end (sample-accurate). The block comes back as
    // 1..maxSegments pieces in playing order; the caller renders each at its own offset.
    // Returns 0 when not playing. Real-time safe.
    std::size_t advanceSegments(std::size_t frames, Segment* out, std::size_t maxSegments) noexcept;

    // Loop region [start, end) in frames. Set from the UI thread. A region shorter than
    // kMinLoopFrames, or one past 2^32 frames, turns the loop off.
    void setLoop(std::size_t startFrame, std::size_t endFrame, bool enabled) noexcept;
    [[nodiscard]] bool loopActive() const noexcept;

    [[nodiscard]] TransportState state() const noexcept;
    [[nodiscard]] std::size_t positionFrames() const noexcept;
    [[nodiscard]] bool isPlaying() const noexcept;

    // Tempo, time signature & PPQ
    void setBpm(double bpm) noexcept;
    [[nodiscard]] double bpm() const noexcept;

    void setTimeSignature(int numerator, int denominator) noexcept;
    [[nodiscard]] int timeSignatureNumerator() const noexcept;
    [[nodiscard]] int timeSignatureDenominator() const noexcept;

    void setPpq(int ppq) noexcept;
    [[nodiscard]] int ppq() const noexcept;

    // Musical time conversions
    [[nodiscard]] double samplesPerBeat(double sampleRate) const noexcept;
    [[nodiscard]] double beatsPerBar() const noexcept;
    [[nodiscard]] double framesToBeats(std::size_t frames, double sampleRate) const noexcept;
    [[nodiscard]] std::size_t beatsToFrames(double beats, double sampleRate) const noexcept;
    [[nodiscard]] std::int64_t beatsToPpq(double beats) const noexcept;
    [[nodiscard]] double ppqToBeats(std::int64_t ticks) const noexcept;
    [[nodiscard]] std::size_t ppqToFrames(std::int64_t ticks, double sampleRate) const noexcept;
    [[nodiscard]] std::int64_t framesToPpq(std::size_t frames, double sampleRate) const noexcept;
    [[nodiscard]] MusicalPosition positionAtFrames(std::size_t frames, double sampleRate) const noexcept;

    // Seconds / frames helpers
    [[nodiscard]] double positionSeconds(unsigned int sampleRate) const noexcept;
    void seekSeconds(double seconds, unsigned int sampleRate) noexcept;

    [[nodiscard]] static constexpr double framesToSeconds(std::size_t frames, unsigned int sampleRate) noexcept {
        if (sampleRate == 0) {
            return 0.0;
        }
        return static_cast<double>(frames) / static_cast<double>(sampleRate);
    }

    [[nodiscard]] static std::size_t secondsToFrames(double seconds, unsigned int sampleRate) noexcept;

private:
    std::atomic<TransportState> state_{TransportState::Stopped};
    std::atomic<double> bpm_{120.0};
    std::atomic<int> timeSigNum_{4};
    std::atomic<int> timeSigDen_{4};
    std::atomic<int> ppq_{kDefaultPpq};

    // Low 48 bits: position in frames. High 16 bits: version, bumped by seek()/stop() so a
    // late advance() can never apply its step on top of a reset (no ABA).
    static constexpr std::uint64_t kPosMask = (std::uint64_t{1} << 48) - 1;
    std::atomic<std::uint64_t> positionWord_{0};
    void resetPosition(std::size_t frame) noexcept;

    // Loop start (high 32 bits) and end (low 32 bits) in one word so the audio thread always
    // reads a matching pair. end <= start means no loop.
    std::atomic<std::uint64_t> loopWord_{0};
};

#include "Transport.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

void Transport::play() noexcept {
    state_.store(TransportState::Playing, std::memory_order_release);
}

void Transport::pause() noexcept {
    const TransportState current = state_.load(std::memory_order_acquire);
    if (current == TransportState::Playing) {
        state_.store(TransportState::Paused, std::memory_order_release);
    }
}

void Transport::stop() noexcept {
    // State first, so an in-flight advance() sees "not playing" as soon as the position changes.
    state_.store(TransportState::Stopped, std::memory_order_release);
    resetPosition(0);
}

void Transport::seek(std::size_t frame) noexcept {
    resetPosition(frame);
}

void Transport::resetPosition(std::size_t frame) noexcept {
    const std::uint64_t clampedFrame =
        std::min<std::uint64_t>(static_cast<std::uint64_t>(frame), kPosMask);
    // The version bump makes an in-flight advance() fail its CAS, even when seeking to the same frame.
    std::uint64_t word = positionWord_.load(std::memory_order_acquire);
    while (true) {
        const std::uint64_t version = ((word >> 48) + 1u) & 0xFFFFu;
        const std::uint64_t next = (version << 48) | clampedFrame;
        if (positionWord_.compare_exchange_weak(word, next, std::memory_order_acq_rel, std::memory_order_acquire)) return;
    }
}

std::size_t Transport::advance(std::size_t frames) noexcept {
    std::uint64_t word = positionWord_.load(std::memory_order_acquire);
    while (true) {
        const std::size_t current = static_cast<std::size_t>(word & kPosMask);
        if (state_.load(std::memory_order_acquire) != TransportState::Playing) return current;

        const std::uint64_t next = (word & ~kPosMask) | ((static_cast<std::uint64_t>(current) + frames) & kPosMask);
        if (positionWord_.compare_exchange_weak(word, next, std::memory_order_acq_rel, std::memory_order_acquire))
            return current;
        // CAS failed: a seek()/stop() changed the word. 'word' is the new value; re-check state and retry.
    }
}

std::size_t Transport::advanceSegments(std::size_t frames, Segment* out, std::size_t maxSegments) noexcept {
    if (out == nullptr || maxSegments == 0) return 0;
    std::uint64_t word = positionWord_.load(std::memory_order_acquire);
    while (true) {
        if (state_.load(std::memory_order_acquire) != TransportState::Playing) return 0;

        const std::uint64_t loop = loopWord_.load(std::memory_order_acquire);
        const std::uint64_t loopStart = loop >> 32;
        const std::uint64_t loopEnd = loop & 0xFFFFFFFFu;
        const bool looping = loopEnd >= loopStart + kMinLoopFrames;

        std::uint64_t pos = word & kPosMask;
        std::size_t remaining = frames;
        std::size_t count = 0;
        while (remaining > 0 && count < maxSegments) {
            std::size_t take = remaining;
            bool wrap = false;
            if (looping && pos < loopEnd) {          // past the end already: just play on
                const std::uint64_t room = loopEnd - pos;
                if (room <= remaining) { take = static_cast<std::size_t>(room); wrap = true; }
            }
            out[count++] = Segment{static_cast<std::size_t>(pos), take};
            remaining -= take;
            pos = wrap ? loopStart : ((pos + take) & kPosMask);
        }
        // If maxSegments ran out, the rest of the block stays silent and time moves on from here.

        const std::uint64_t next = (word & ~kPosMask) | pos;
        if (positionWord_.compare_exchange_weak(word, next, std::memory_order_acq_rel, std::memory_order_acquire))
            return count;
        // seek()/stop() got in between: 'word' is the new value; start again from it.
    }
}

void Transport::setLoop(std::size_t startFrame, std::size_t endFrame, bool enabled) noexcept {
    constexpr std::size_t kMax32 = 0xFFFFFFFFu;
    if (!enabled || endFrame > kMax32 || endFrame < startFrame + kMinLoopFrames) {
        loopWord_.store(0, std::memory_order_release);
        return;
    }
    loopWord_.store((static_cast<std::uint64_t>(startFrame) << 32) | static_cast<std::uint64_t>(endFrame),
                    std::memory_order_release);
}

bool Transport::loopActive() const noexcept {
    const std::uint64_t loop = loopWord_.load(std::memory_order_acquire);
    return (loop & 0xFFFFFFFFu) != 0;
}

TransportState Transport::state() const noexcept {
    return state_.load(std::memory_order_acquire);
}

std::size_t Transport::positionFrames() const noexcept {
    return static_cast<std::size_t>(positionWord_.load(std::memory_order_acquire) & kPosMask);
}

bool Transport::isPlaying() const noexcept {
    return state() == TransportState::Playing;
}

void Transport::setBpm(double newBpm) noexcept {
    if (!std::isfinite(newBpm)) return;
    const double clamped = std::clamp(newBpm, 20.0, 999.0);
    bpm_.store(clamped, std::memory_order_release);
}

double Transport::bpm() const noexcept {
    return bpm_.load(std::memory_order_acquire);
}

void Transport::setTimeSignature(int numerator, int denominator) noexcept {
    const int num = (numerator < 1) ? 1 : numerator;
    int den = 4;
    switch (denominator) {
        case 1:
        case 2:
        case 4:
        case 8:
        case 16:
            den = denominator;
            break;
        default:
            den = 4;
            break;
    }
    timeSigNum_.store(num, std::memory_order_release);
    timeSigDen_.store(den, std::memory_order_release);
}

int Transport::timeSignatureNumerator() const noexcept {
    return timeSigNum_.load(std::memory_order_acquire);
}

int Transport::timeSignatureDenominator() const noexcept {
    return timeSigDen_.load(std::memory_order_acquire);
}

void Transport::setPpq(int newPpq) noexcept {
    ppq_.store(newPpq > 0 ? newPpq : kDefaultPpq, std::memory_order_release);
}

int Transport::ppq() const noexcept {
    return ppq_.load(std::memory_order_acquire);
}

double Transport::samplesPerBeat(double sampleRate) const noexcept {
    if (sampleRate <= 0.0 || !std::isfinite(sampleRate)) return 0.0;
    const double currentBpm = bpm();
    if (currentBpm <= 0.0) return 0.0;
    return (sampleRate * 60.0) / currentBpm;
}

double Transport::beatsPerBar() const noexcept {
    const double num = static_cast<double>(timeSignatureNumerator());
    const double den = static_cast<double>(timeSignatureDenominator());
    return num * (4.0 / den);
}

double Transport::framesToBeats(std::size_t frames, double sampleRate) const noexcept {
    const double spb = samplesPerBeat(sampleRate);
    if (spb <= 0.0) return 0.0;
    return static_cast<double>(frames) / spb;
}

std::size_t Transport::beatsToFrames(double beats, double sampleRate) const noexcept {
    if (beats <= 0.0 || !std::isfinite(beats)) return 0;
    const double spb = samplesPerBeat(sampleRate);
    if (spb <= 0.0) return 0;
    const double exactFrames = beats * spb;
    const double maxFrames = static_cast<double>(std::numeric_limits<std::size_t>::max());
    if (exactFrames >= maxFrames) {
        return std::numeric_limits<std::size_t>::max();
    }
    return static_cast<std::size_t>(std::llround(exactFrames));
}

std::int64_t Transport::beatsToPpq(double beats) const noexcept {
    if (!std::isfinite(beats)) return 0;
    return static_cast<std::int64_t>(std::llround(beats * static_cast<double>(ppq())));
}

double Transport::ppqToBeats(std::int64_t ticks) const noexcept {
    const int p = ppq();
    if (p <= 0) return 0.0;
    return static_cast<double>(ticks) / static_cast<double>(p);
}

std::size_t Transport::ppqToFrames(std::int64_t ticks, double sampleRate) const noexcept {
    return beatsToFrames(ppqToBeats(ticks), sampleRate);
}

std::int64_t Transport::framesToPpq(std::size_t frames, double sampleRate) const noexcept {
    return beatsToPpq(framesToBeats(frames, sampleRate));
}

MusicalPosition Transport::positionAtFrames(std::size_t frames, double sampleRate) const noexcept {
    const double totalBeats = framesToBeats(frames, sampleRate);
    const double bpb = beatsPerBar();
    const double safeBpb = (bpb > 0.0) ? bpb : 4.0;

    const std::size_t barIndex = static_cast<std::size_t>(totalBeats / safeBpb);
    const double beatOffsetInBar = totalBeats - (static_cast<double>(barIndex) * safeBpb);

    return MusicalPosition{
        .bar = barIndex + 1,
        .beatInBar = beatOffsetInBar + 1.0,
        .totalBeats = totalBeats,
        .ppqTick = beatsToPpq(totalBeats)
    };
}

double Transport::positionSeconds(unsigned int sampleRate) const noexcept {
    return framesToSeconds(positionFrames(), sampleRate);
}

void Transport::seekSeconds(double seconds, unsigned int sampleRate) noexcept {
    seek(secondsToFrames(seconds, sampleRate));
}

std::size_t Transport::secondsToFrames(double seconds, unsigned int sampleRate) noexcept {
    if (sampleRate == 0 || seconds <= 0.0 || !std::isfinite(seconds)) {
        return 0;
    }
    const double exactFrames = seconds * static_cast<double>(sampleRate);
    const double maxFrames = static_cast<double>(std::numeric_limits<std::size_t>::max());
    if (exactFrames >= maxFrames) {
        return std::numeric_limits<std::size_t>::max();
    }
    return static_cast<std::size_t>(std::llround(exactFrames));
}

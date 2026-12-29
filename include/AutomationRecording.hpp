#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

// What the audio thread reports while an armed automation lane's knob is being moved by hand: once a block,
// the knob's value and the song position it belongs to (already shifted by the plugin delay compensation, so
// it is the position the lane would be read at).
struct AutomationTakeSample {
    std::uint32_t laneId{0};    // AutomationLane::id()
    std::uint16_t owner{0};     // a track's index, or kBusFlag | a return bus's index
    float value{0.0f};          // NaN = the take of this lane ends here (touch mode: the hand let go)
    double beat{0.0};
    // laneId 0: a knob that no lane drives yet, moved by hand while the Auto button is on. What knob it is
    // (the recorder makes the lane when playback stops):
    std::uint8_t kind{0};       // AutomationTarget::Kind
    std::uint8_t slot{0};       // SendLevel: the send slot. EffectParam / ClapParam: the effect slot
    std::uint16_t param{0};     // EffectParam: the number of the knob in the effect
    std::uint32_t clapId{0};    // ClapParam: the plugin's parameter id

    static constexpr std::uint16_t kBusFlag = 0x8000;
};

// One writer (the audio thread) and one reader (the UI thread), no locks, no allocation. When it is full a
// sample is dropped and counted (the UI drains it every frame, so that takes many seconds of silence).
class AutomationTakeRing {
public:
    static constexpr std::size_t kCapacity = 1u << 14;

    // Audio thread.
    bool push(const AutomationTakeSample& s) noexcept {
        const std::size_t head = head_.load(std::memory_order_relaxed);
        const std::size_t next = (head + 1) % kCapacity;
        if (next == tail_.load(std::memory_order_acquire)) {
            dropped_.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        buf_[head] = s;
        head_.store(next, std::memory_order_release);
        return true;
    }
    // UI thread. False when empty.
    bool pop(AutomationTakeSample& out) noexcept {
        const std::size_t tail = tail_.load(std::memory_order_relaxed);
        if (tail == head_.load(std::memory_order_acquire)) return false;
        out = buf_[tail];
        tail_.store((tail + 1) % kCapacity, std::memory_order_release);
        return true;
    }
    // UI thread. How many samples were lost since the last call.
    [[nodiscard]] std::uint32_t takeDropped() noexcept { return dropped_.exchange(0, std::memory_order_relaxed); }

private:
    std::array<AutomationTakeSample, kCapacity> buf_{};
    std::atomic<std::size_t> head_{0};
    std::atomic<std::size_t> tail_{0};
    std::atomic<std::uint32_t> dropped_{0};
};

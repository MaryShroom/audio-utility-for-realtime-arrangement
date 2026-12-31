#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

// Input monitoring: the capture thread (RecordSession::feed) pushes what the input hears, the audio callback pops it
// and adds it to the output. One producer, one consumer, lock-free, no allocation after construction.
// The producer only pushes while `enabled()`; the consumer throws everything away while it is not.
class MonitorRing {
public:
    static constexpr std::size_t kCapacity = 16384;   // frames (a power of two)

    void setEnabled(bool on) noexcept { enabled_.store(on, std::memory_order_release); }
    [[nodiscard]] bool enabled() const noexcept { return enabled_.load(std::memory_order_acquire); }

    // Producer. `lr` holds `frames` interleaved stereo frames. What does not fit is dropped.
    void push(const float* lr, std::size_t frames) noexcept {
        const std::uint64_t head = head_.load(std::memory_order_relaxed);
        const std::uint64_t tail = tail_.load(std::memory_order_acquire);
        const std::size_t room = kCapacity - static_cast<std::size_t>(head - tail);
        const std::size_t n = frames < room ? frames : room;
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t slot = static_cast<std::size_t>((head + i) & (kCapacity - 1));
            left_[slot] = lr[2 * i];
            right_[slot] = lr[2 * i + 1];
        }
        head_.store(head + n, std::memory_order_release);
    }

    // Consumer.
    [[nodiscard]] std::size_t available() const noexcept {
        return static_cast<std::size_t>(head_.load(std::memory_order_acquire) - tail_.load(std::memory_order_relaxed));
    }
    // Moves up to `frames` frames into `l` and `r`; returns how many.
    std::size_t pop(float* l, float* r, std::size_t frames) noexcept {
        const std::uint64_t tail = tail_.load(std::memory_order_relaxed);
        const std::size_t n = frames < available() ? frames : available();
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t slot = static_cast<std::size_t>((tail + i) & (kCapacity - 1));
            l[i] = left_[slot];
            r[i] = right_[slot];
        }
        tail_.store(tail + n, std::memory_order_release);
        return n;
    }
    // Throws the oldest frames away until at most `keep` are left (keeps the delay short).
    void trimTo(std::size_t keep) noexcept {
        const std::size_t have = available();
        if (have > keep) tail_.store(tail_.load(std::memory_order_relaxed) + (have - keep), std::memory_order_release);
    }

private:
    std::array<float, kCapacity> left_{};
    std::array<float, kCapacity> right_{};
    std::atomic<std::uint64_t> head_{0};
    std::atomic<std::uint64_t> tail_{0};
    std::atomic<bool> enabled_{false};
};

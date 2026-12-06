#pragma once

#include <atomic>
#include <cstddef>
#include <span>

class AudioEffect {
public:
    virtual ~AudioEffect() = default;

    // Called on setup/control thread to configure sample rate and preallocate buffers.
    virtual void prepare(double sampleRate, std::size_t maxBlockFrames) = 0;

    // Clears internal filter/delay state without allocating.
    virtual void reset() noexcept = 0;

    // Real-time audio thread entry point: processes left/right spans in place.
    // Must perform zero heap allocations and zero locks.
    virtual void process(std::span<float> left, std::span<float> right) noexcept = 0;

    void setBypassed(bool bypassed) noexcept {
        bypassed_.store(bypassed, std::memory_order_release);
    }

    [[nodiscard]] bool isBypassed() const noexcept {
        return bypassed_.load(std::memory_order_acquire);
    }

protected:
    [[nodiscard]] std::size_t effectiveFrameCount(std::span<float> left, std::span<float> right) const noexcept {
        return left.size() < right.size() ? left.size() : right.size();
    }

private:
    std::atomic<bool> bypassed_{false};
};

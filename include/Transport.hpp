#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

enum class TransportState : uint8_t {
    Stopped = 0,
    Playing = 1,
    Paused = 2
};

class Transport {
public:
    Transport() = default;

    void play() noexcept;
    void pause() noexcept;
    void stop() noexcept;
    void seek(std::size_t frame) noexcept;

    // Called from the real-time audio thread; never allocates or locks.
    std::size_t advance(std::size_t frames) noexcept;

    [[nodiscard]] TransportState state() const noexcept;
    [[nodiscard]] std::size_t positionFrames() const noexcept;
    [[nodiscard]] bool isPlaying() const noexcept;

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
    std::atomic<std::size_t> positionFrames_{0};
};

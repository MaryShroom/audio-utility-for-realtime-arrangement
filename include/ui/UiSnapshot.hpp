#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace aura::ui {

inline constexpr std::size_t kMaxSnapshotTracks = 32;

struct TrackSnapshot {
    float peakLeft{0.0f};
    float peakRight{0.0f};
    float gainDb{0.0f};
    bool muted{false};
    bool solo{false};
};

struct UiSnapshot {
    double bpm{120.0};
    double songPosBeats{0.0};
    double positionSeconds{0.0};
    std::int32_t barNumber{0};
    std::int32_t beatInBar{0};
    bool playing{false};
    bool paused{false};
    std::uint32_t sampleRate{48000};
    std::int32_t beatsPerBar{4};
    float masterPeakLeft{0.0f};
    float masterPeakRight{0.0f};
    std::size_t trackCount{0};
    std::array<TrackSnapshot, kMaxSnapshotTracks> tracks{};
};

// Double-buffered publisher/consumer using an atomic active-read index.
class SnapshotBridge {
public:
    void publish(const UiSnapshot& next) noexcept {
        const std::size_t writeIdx = 1u - activeIndex_.load(std::memory_order_acquire);
        buffers_[writeIdx] = next;
        activeIndex_.store(writeIdx, std::memory_order_release);
    }

    [[nodiscard]] UiSnapshot read() const noexcept {
        const std::size_t readIdx = activeIndex_.load(std::memory_order_acquire);
        return buffers_[readIdx];
    }

private:
    std::array<UiSnapshot, 2> buffers_{};
    std::atomic<std::size_t> activeIndex_{0};
};

} // namespace aura::ui

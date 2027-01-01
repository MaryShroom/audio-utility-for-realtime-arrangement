#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace aura::ui {

inline constexpr std::size_t kMaxSnapshotTracks = 32;
inline constexpr std::size_t kMaxSnapshotBuses = 16;   // kMaxReturnBuses

struct TrackSnapshot {
    float peakLeft{0.0f};
    float peakRight{0.0f};
    float gainDb{0.0f};
    float gain{1.0f};
    float pan{0.0f};
    bool muted{false};
    bool solo{false};
    std::uint8_t colour{0};   // palette index, see TrackColours.hpp (0 = none)
    bool isBus{false};        // a return bus strip: no solo, drawn with a dark band
    // An automation lane with points drives this control (the strip marks it with a small red square).
    bool gainDriven{false};
    bool panDriven{false};
    bool muteDriven{false};
    // ... and a hand move has taken the knob from it (until the next play): the square is drawn hollow.
    bool gainHand{false};
    bool panHand{false};
    bool muteHand{false};
    char name[32]{};
};

struct UiSnapshot {
    double bpm{120.0};
    double songPosBeats{0.0};
    double positionSeconds{0.0};
    std::int32_t barNumber{0};
    double beatInBar{1.0};
    bool playing{false};
    bool paused{false};
    std::uint32_t sampleRate{48000};
    std::int32_t beatsPerBar{4};
    std::int32_t timeSigDenom{4};
    float masterPeakLeft{0.0f};
    float masterPeakRight{0.0f};
    float masterGain{1.0f};
    // The master lane drives the master fader (red square); hollow when a hand move took over.
    bool masterGainDriven{false};
    bool masterGainHand{false};
    std::size_t trackCount{0};
    std::array<TrackSnapshot, kMaxSnapshotTracks> tracks{};
    std::size_t busCount{0};   // the return buses in use; their strips come after the tracks
    std::array<TrackSnapshot, kMaxSnapshotBuses> buses{};
};

inline void copyTrackName(TrackSnapshot& dst, const char* src) noexcept {
    if (!src || src[0] == '\0') {
        dst.name[0] = '\0';
        return;
    }
    std::snprintf(dst.name, sizeof(dst.name), "%s", src);
    dst.name[sizeof(dst.name) - 1] = '\0';
}

// Double-buffered publisher/consumer using an atomic active-read index. Both calls are on the UI thread
// today; a writer on another thread could overwrite the buffer while read() copies it.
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

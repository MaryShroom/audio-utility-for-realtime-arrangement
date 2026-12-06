#pragma once

#include "AudioTrack.hpp"

#include <atomic>
#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <vector>

struct PeakMeter {
    std::atomic<float> left{0.0f};
    std::atomic<float> right{0.0f};

    void recordBlock(std::span<const float> leftSamples, std::span<const float> rightSamples) noexcept;
    void decay(float factor) noexcept;
    void reset() noexcept;

    [[nodiscard]] float peakLeft() const noexcept {
        return left.load(std::memory_order_acquire);
    }

    [[nodiscard]] float peakRight() const noexcept {
        return right.load(std::memory_order_acquire);
    }
};

struct MixerTrack {
    std::unique_ptr<AudioTrack> track;

    std::atomic<float> gain{1.0f};
    std::atomic<float> pan{0.0f}; // -1.0f (left) .. 0.0f (center) .. +1.0f (right)
    std::atomic<bool> mute{false};
    std::atomic<bool> solo{false};

    explicit MixerTrack(std::string name = "Track")
        : track(std::make_unique<AudioTrack>(std::move(name))) {}

    PeakMeter meter;

    [[nodiscard]] float peakLeft() const noexcept { return meter.peakLeft(); }
    [[nodiscard]] float peakRight() const noexcept { return meter.peakRight(); }

    void setGain(float newGain) noexcept {
        gain.store(newGain < 0.0f ? 0.0f : newGain, std::memory_order_release);
    }

    [[nodiscard]] float getGain() const noexcept {
        return gain.load(std::memory_order_acquire);
    }

    void setPan(float newPan) noexcept {
        if (newPan < -1.0f) newPan = -1.0f;
        if (newPan > 1.0f) newPan = 1.0f;
        pan.store(newPan, std::memory_order_release);
    }

    [[nodiscard]] float getPan() const noexcept {
        return pan.load(std::memory_order_acquire);
    }

    void setMute(bool muted) noexcept {
        mute.store(muted, std::memory_order_release);
    }

    [[nodiscard]] bool isMuted() const noexcept {
        return mute.load(std::memory_order_acquire);
    }

    void setSolo(bool soloed) noexcept {
        solo.store(soloed, std::memory_order_release);
    }

    [[nodiscard]] bool isSolo() const noexcept {
        return solo.load(std::memory_order_acquire);
    }
};

class Mixer {
public:
    Mixer() = default;

    // Call on control/setup thread before real-time rendering to reserve scratch capacity.
    void prepare(std::size_t maxFrames);

    // Call on control/setup thread when not concurrently iterating from the audio thread.
    MixerTrack& addTrack(std::string name = "Track");
    void clearTracks();

    [[nodiscard]] std::size_t trackCount() const noexcept { return tracks_.size(); }
    [[nodiscard]] MixerTrack& trackAt(std::size_t index) { return *tracks_.at(index); }
    [[nodiscard]] const MixerTrack& trackAt(std::size_t index) const { return *tracks_.at(index); }

    [[nodiscard]] float masterPeakLeft() const noexcept { return masterMeter_.peakLeft(); }
    [[nodiscard]] float masterPeakRight() const noexcept { return masterMeter_.peakRight(); }

    void resetAllPeaks() noexcept {
        masterMeter_.reset();
        for (const auto& mTrack : tracks_) {
            if (mTrack) {
                mTrack->meter.reset();
            }
        }
    }

    // Real-time audio thread entry point: zeroes masterLeft/masterRight,
    // renders active tracks, applies gain + constant-power pan, and sums into master.
    // Performs zero heap allocations and zero locks.
    void renderMaster(
        std::size_t startFrame,
        std::size_t numFrames,
        std::span<float> masterLeft,
        std::span<float> masterRight
    ) noexcept;

private:
    std::vector<std::unique_ptr<MixerTrack>> tracks_;
    std::vector<float> scratchLeft_;
    std::vector<float> scratchRight_;

    PeakMeter masterMeter_;
};

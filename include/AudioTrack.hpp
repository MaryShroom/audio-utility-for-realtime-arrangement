#pragma once

#include "AudioClip.hpp"

#include <atomic>
#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <vector>

class AudioTrack {
public:
    explicit AudioTrack(std::string name = "Track");
    ~AudioTrack();
    AudioTrack(const AudioTrack&) = delete;
    AudioTrack& operator=(const AudioTrack&) = delete;

    void setName(std::string name);
    [[nodiscard]] const std::string& name() const noexcept { return name_; }

    // The clip list is replaced as a whole and published atomically, so the audio thread
    // always sees a complete list and clips can be edited while playing.
    // addClip / clearClips / setClips: control (UI) thread only, one writer at a time.
    void addClip(AudioClip clip);
    void clearClips();
    void setClips(std::vector<AudioClip> clips);

    // The current list. Control (UI) thread only: the reference stays valid until the next
    // addClip / clearClips / setClips call.
    [[nodiscard]] const std::vector<AudioClip>& clips() const noexcept {
        return live_.load(std::memory_order_acquire)->clips;
    }

    // Accumulates clip audio for [startFrame, startFrame + numFrames) into leftOut/rightOut.
    // Performs zero heap allocations and zero locks. One audio thread at a time.
    void renderStereo(
        std::size_t startFrame,
        std::size_t numFrames,
        std::span<float> leftOut,
        std::span<float> rightOut
    ) const noexcept;

private:
    struct ClipList {
        std::vector<AudioClip> clips;
    };

    void publish(std::vector<AudioClip> clips);
    void reclaimRetired();

    std::string name_;
    std::atomic<const ClipList*> live_;                  // the list the audio thread reads
    mutable std::atomic<const ClipList*> hazard_{nullptr};   // the list it is reading right now
    std::vector<std::unique_ptr<const ClipList>> retired_;   // replaced lists, freed once unused
};

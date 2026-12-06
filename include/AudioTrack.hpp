#pragma once

#include "AudioClip.hpp"

#include <cstddef>
#include <span>
#include <string>
#include <vector>

class AudioTrack {
public:
    explicit AudioTrack(std::string name = "Track");

    void setName(std::string name);
    [[nodiscard]] const std::string& name() const noexcept { return name_; }

    void addClip(AudioClip clip);
    void clearClips() noexcept;
    [[nodiscard]] const std::vector<AudioClip>& clips() const noexcept { return clips_; }

    // Accumulates clip audio for [startFrame, startFrame + numFrames) into leftOut/rightOut.
    // Performs zero heap allocations and zero locks.
    void renderStereo(
        std::size_t startFrame,
        std::size_t numFrames,
        std::span<float> leftOut,
        std::span<float> rightOut
    ) const noexcept;

private:
    std::string name_;
    std::vector<AudioClip> clips_;
};

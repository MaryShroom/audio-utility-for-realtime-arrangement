#pragma once

#include "AudioClipData.hpp"

#include <cstddef>

struct AudioClip {
    const AudioClipData* data{nullptr};
    std::size_t timelineStartFrame{0};
    std::size_t sourceOffsetFrame{0};
    std::size_t lengthFrames{0};

    [[nodiscard]] bool isValid() const noexcept {
        if (data == nullptr || data->empty() || lengthFrames == 0) {
            return false;
        }
        if (sourceOffsetFrame >= data->frameCount()) {
            return false;
        }
        const std::size_t availableFrames = data->frameCount() - sourceOffsetFrame;
        return lengthFrames <= availableFrames;
    }

    [[nodiscard]] std::size_t timelineEndFrame() const noexcept {
        if (lengthFrames > static_cast<std::size_t>(-1) - timelineStartFrame) {
            return static_cast<std::size_t>(-1);
        }
        return timelineStartFrame + lengthFrames;
    }

    [[nodiscard]] bool containsFrame(std::size_t timelineFrame) const noexcept {
        if (!isValid()) {
            return false;
        }
        return timelineFrame >= timelineStartFrame && timelineFrame < timelineEndFrame();
    }

    [[nodiscard]] float sampleAtTimelineFrame(std::size_t timelineFrame, unsigned int channel) const noexcept {
        if (!containsFrame(timelineFrame)) {
            return 0.0f;
        }
        const std::size_t relativeFrame = timelineFrame - timelineStartFrame;
        const std::size_t sourceFrame = sourceOffsetFrame + relativeFrame;
        return data->sampleAt(sourceFrame, channel);
    }
};

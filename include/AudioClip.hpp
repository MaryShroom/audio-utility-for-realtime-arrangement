#pragma once

// One placement of AudioClipData on a track. Positions and lengths are in frames;
// `data` is not owned and must outlive the clip.

#include "AudioClipData.hpp"

#include <cstddef>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

enum class FadeCurve {
    Linear,
    Cosine
};

struct AudioClip {
public:
    const AudioClipData* data{nullptr};
    std::size_t timelineStartFrame{0};
    std::size_t sourceOffsetFrame{0};
    std::size_t lengthFrames{0};
    std::size_t fadeInFrames{0};
    std::size_t fadeOutFrames{0};
    FadeCurve fadeCurve{FadeCurve::Cosine};
    float gain{1.0f};   // clip volume as a plain multiplier: 1 = as recorded, 0 = silent, kMaxGain = about +12 dB
    static constexpr float kMaxGain = 4.0f;

    // The gain the audio thread uses: a bad value (from a damaged file) plays as 1, one too big is cut.
    [[nodiscard]] float safeGain() const noexcept {
        return std::isfinite(gain) ? std::clamp(gain, 0.0f, kMaxGain) : 1.0f;
    }

    [[nodiscard]] std::size_t endFrame() const noexcept {
        return timelineEndFrame();
    }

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

    [[nodiscard]] bool trimStartTo(std::size_t newStartFrame) noexcept {
        if (!isValid()) {
            return false;
        }
        const std::size_t currentEnd = timelineEndFrame();
        if (newStartFrame >= currentEnd) {
            return false;
        }

        if (newStartFrame >= timelineStartFrame) {
            const std::size_t advance = newStartFrame - timelineStartFrame;
            if (advance >= lengthFrames || sourceOffsetFrame + advance >= data->frameCount()) {
                return false;
            }
            timelineStartFrame += advance;
            sourceOffsetFrame += advance;
            lengthFrames -= advance;
        } else {
            const std::size_t pullBack = timelineStartFrame - newStartFrame;
            const std::size_t allowed = std::min(pullBack, sourceOffsetFrame);
            if (allowed == 0) {
                return false;
            }
            timelineStartFrame -= allowed;
            sourceOffsetFrame -= allowed;
            lengthFrames += allowed;
        }

        clampFades();
        return true;
    }

    [[nodiscard]] bool trimEndTo(std::size_t newEndFrame) noexcept {
        if (!isValid() || newEndFrame <= timelineStartFrame) {
            return false;
        }
        const std::size_t available = data->frameCount() - sourceOffsetFrame;
        const std::size_t requested = newEndFrame - timelineStartFrame;
        const std::size_t nextLen = std::min(requested, available);
        if (nextLen == 0) {
            return false;
        }
        lengthFrames = nextLen;
        clampFades();
        return true;
    }

    [[nodiscard]] std::optional<AudioClip> splitAt(std::size_t splitFrame) noexcept {
        if (!containsFrame(splitFrame) || splitFrame == timelineStartFrame) {
            return std::nullopt;
        }

        const std::size_t leftLen = splitFrame - timelineStartFrame;
        const std::size_t rightLen = lengthFrames - leftLen;
        const std::size_t rightSourceOffset = sourceOffsetFrame + leftLen;

        if (rightLen == 0 || rightSourceOffset >= data->frameCount()) {
            return std::nullopt;
        }

        AudioClip right = *this;
        right.timelineStartFrame = splitFrame;
        right.sourceOffsetFrame = rightSourceOffset;
        right.lengthFrames = std::min(rightLen, data->frameCount() - rightSourceOffset);
        right.fadeInFrames = 0;
        right.clampFades();

        lengthFrames = leftLen;
        fadeOutFrames = 0;
        clampFades();

        return right;
    }

    [[nodiscard]] AudioClip duplicate(std::size_t newTimelineStartFrame) const noexcept {
        AudioClip copy = *this;
        copy.timelineStartFrame = newTimelineStartFrame;
        copy.clampFades();
        return copy;
    }

    [[nodiscard]] float envelopeGainAtTimelineFrame(std::size_t timelineFrame) const noexcept {
        if (!containsFrame(timelineFrame)) {
            return 0.0f;
        }
        const std::size_t rel = timelineFrame - timelineStartFrame;
        float gain = 1.0f;

        if (fadeInFrames > 0 && rel < fadeInFrames) {
            const float t = static_cast<float>(rel) / static_cast<float>(fadeInFrames);
            gain *= (fadeCurve == FadeCurve::Cosine)
                        ? 0.5f * (1.0f - std::cos(std::numbers::pi_v<float> * t))
                        : t;
        }

        if (fadeOutFrames > 0 && rel + fadeOutFrames > lengthFrames) {
            const std::size_t fromEnd = lengthFrames - rel;
            const float t = static_cast<float>(fromEnd) / static_cast<float>(fadeOutFrames);
            gain *= (fadeCurve == FadeCurve::Cosine)
                        ? 0.5f * (1.0f - std::cos(std::numbers::pi_v<float> * t))
                        : t;
        }

        return std::clamp(gain, 0.0f, 1.0f);
    }

private:
    void clampFades() noexcept {
        if (lengthFrames == 0) {
            fadeInFrames = 0;
            fadeOutFrames = 0;
            return;
        }
        fadeInFrames = std::min(fadeInFrames, lengthFrames);
        fadeOutFrames = std::min(fadeOutFrames, lengthFrames);
        if (fadeInFrames + fadeOutFrames > lengthFrames) {
            const float scale = static_cast<float>(lengthFrames) /
                                static_cast<float>(fadeInFrames + fadeOutFrames);
            fadeInFrames = static_cast<std::size_t>(static_cast<float>(fadeInFrames) * scale);
            fadeOutFrames = lengthFrames - fadeInFrames;
        }
    }
};

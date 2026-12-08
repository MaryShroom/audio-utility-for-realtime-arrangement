#include "AudioTrack.hpp"

#include <algorithm>
#include <utility>

AudioTrack::AudioTrack(std::string name)
    : name_(std::move(name)) {}

void AudioTrack::setName(std::string name) {
    name_ = std::move(name);
}

void AudioTrack::addClip(AudioClip clip) {
    if (clip.isValid()) {
        clips_.push_back(clip);
    }
}

void AudioTrack::clearClips() noexcept {
    clips_.clear();
}

void AudioTrack::renderStereo(
    std::size_t startFrame,
    std::size_t numFrames,
    std::span<float> leftOut,
    std::span<float> rightOut
) const noexcept {
    const std::size_t framesToRender = std::min({numFrames, leftOut.size(), rightOut.size()});
    if (framesToRender == 0) {
        return;
    }

    for (const AudioClip& clip : clips_) {
        if (!clip.isValid()) {
            continue;
        }

        const std::size_t clipStart = clip.timelineStartFrame;
        const std::size_t clipEnd = clip.timelineEndFrame();
        const std::size_t blockEnd = startFrame + framesToRender;

        const std::size_t overlapStart = std::max(startFrame, clipStart);
        const std::size_t overlapEnd = std::min(blockEnd, clipEnd);
        if (overlapStart >= overlapEnd) {
            continue;
        }

        const unsigned int srcChannels = clip.data->channels();
        const std::size_t srcFrameCount = clip.data->frameCount();
        const float* srcSamples = clip.data->samples().data();

        for (std::size_t frame = overlapStart; frame < overlapEnd; ++frame) {
            const std::size_t outIdx = frame - startFrame;
            const std::size_t srcFrame = clip.sourceOffsetFrame + (frame - clipStart);
            if (srcFrame >= srcFrameCount) {
                break;
            }

            const float env = clip.envelopeGainAtTimelineFrame(frame);
            if (env <= 0.0f) {
                continue;
            }

            const std::size_t baseIdx = srcFrame * static_cast<std::size_t>(srcChannels);
            if (srcChannels == 1) {
                const float mono = srcSamples[baseIdx] * env;
                leftOut[outIdx] += mono;
                rightOut[outIdx] += mono;
            } else {
                const float l = srcSamples[baseIdx] * env;
                const float r = ((srcChannels >= 2) ? srcSamples[baseIdx + 1] : l) * env;
                leftOut[outIdx] += l;
                rightOut[outIdx] += r;
            }
        }
    }
}

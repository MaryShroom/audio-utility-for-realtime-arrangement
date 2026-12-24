#include "AudioTrack.hpp"

#include <algorithm>
#include <utility>

AudioTrack::AudioTrack(std::string name)
    : name_(std::move(name)), live_(new ClipList{}) {}

AudioTrack::~AudioTrack() {
    const ClipList* current = live_.exchange(nullptr, std::memory_order_acq_rel);
    delete current;
}

void AudioTrack::setName(std::string name) {
    name_ = std::move(name);
}

void AudioTrack::addClip(AudioClip clip) {
    if (!clip.isValid()) return;
    std::vector<AudioClip> next = clips();
    next.push_back(clip);
    publish(std::move(next));
}

void AudioTrack::clearClips() {
    publish({});
}

void AudioTrack::setClips(std::vector<AudioClip> clips) {
    publish(std::move(clips));
}

void AudioTrack::publish(std::vector<AudioClip> clips) {
    const ClipList* next = new ClipList{std::move(clips)};
    const ClipList* old = live_.exchange(next, std::memory_order_seq_cst);
    retired_.emplace_back(old);
    reclaimRetired();
}

// Frees every replaced list the audio thread is not reading.
void AudioTrack::reclaimRetired() {
    const ClipList* inUse = hazard_.load(std::memory_order_seq_cst);
    std::erase_if(retired_, [inUse](const std::unique_ptr<const ClipList>& l) { return l.get() != inUse; });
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

    // Announce which list is being read (hazard pointer), so the control thread cannot free it.
    const ClipList* list = nullptr;
    do {
        list = live_.load(std::memory_order_seq_cst);
        hazard_.store(list, std::memory_order_seq_cst);
    } while (list != live_.load(std::memory_order_seq_cst));

    struct Release {
        std::atomic<const ClipList*>& h;
        ~Release() { h.store(nullptr, std::memory_order_release); }
    } release{hazard_};

    for (const AudioClip& clip : list->clips) {
        if (!clip.isValid()) {
            continue;
        }

        const std::size_t clipStart = clip.timelineStartFrame;
        const std::size_t clipEnd = clip.timelineEndFrame();
        const std::size_t blockEnd = startFrame + framesToRender;

        const std::size_t overlapStart = std::max(startFrame, clipStart);
        const std::size_t overlapEnd = std::min(blockEnd, clipEnd);
        if (overlapStart >= overlapEnd) continue;

        const float clipGain = clip.safeGain();
        const unsigned int srcChannels = clip.data->channels();
        const std::size_t srcFrameCount = clip.data->frameCount();
        const float* srcSamples = clip.data->samples().data();

        for (std::size_t frame = overlapStart; frame < overlapEnd; ++frame) {
            const std::size_t outIdx = frame - startFrame;
            const std::size_t rel = frame - clipStart;
            const std::size_t srcFrame = clip.sourceOffsetFrame + rel;
            if (srcFrame >= srcFrameCount) break;

            float env = 1.0f;
            if (clip.fadeInFrames > 0 && rel < clip.fadeInFrames) {
                const float t = static_cast<float>(rel) / static_cast<float>(clip.fadeInFrames);
                env *= (clip.fadeCurve == FadeCurve::Cosine)
                           ? 0.5f * (1.0f - std::cos(std::numbers::pi_v<float> * t))
                           : t;
            }
            if (clip.fadeOutFrames > 0 && rel + clip.fadeOutFrames > clip.lengthFrames) {
                const std::size_t fromEnd = clip.lengthFrames - rel;
                const float t = static_cast<float>(fromEnd) / static_cast<float>(clip.fadeOutFrames);
                env *= (clip.fadeCurve == FadeCurve::Cosine)
                           ? 0.5f * (1.0f - std::cos(std::numbers::pi_v<float> * t))
                           : t;
            }
            env = std::clamp(env, 0.0f, 1.0f) * clipGain;
            if (env <= 0.0f) continue;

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

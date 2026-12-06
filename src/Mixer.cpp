#include "Mixer.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace {
struct PanGains {
    float left{0.70710678f};
    float right{0.70710678f};
};

[[nodiscard]] PanGains computeConstantPowerPan(float pan) noexcept {
    const float clampedPan = std::clamp(pan, -1.0f, 1.0f);
    const float normalized = (clampedPan + 1.0f) * 0.5f; // [0.0f, 1.0f]
    const float angle = normalized * (std::numbers::pi_v<float> * 0.5f); // [0, pi/2]
    return PanGains{
        .left = std::cos(angle),
        .right = std::sin(angle)
    };
}
} // namespace

void Mixer::prepare(std::size_t maxFrames) {
    scratchLeft_.assign(maxFrames, 0.0f);
    scratchRight_.assign(maxFrames, 0.0f);
}

MixerTrack& Mixer::addTrack(std::string name) {
    tracks_.push_back(std::make_unique<MixerTrack>(std::move(name)));
    return *tracks_.back();
}

void Mixer::clearTracks() {
    tracks_.clear();
}

void Mixer::renderMaster(
    std::size_t startFrame,
    std::size_t numFrames,
    std::span<float> masterLeft,
    std::span<float> masterRight
) noexcept {
    const std::size_t framesToRender = std::min({
        numFrames,
        masterLeft.size(),
        masterRight.size(),
        scratchLeft_.size(),
        scratchRight_.size()
    });

    if (framesToRender == 0) return;

    std::fill_n(masterLeft.begin(), framesToRender, 0.0f);
    std::fill_n(masterRight.begin(), framesToRender, 0.0f);

    bool anySolo = false;
    for (const auto& mTrack : tracks_) {
        if (mTrack && mTrack->isSolo()) {
            anySolo = true;
            break;
        }
    }

    for (const auto& mTrack : tracks_) {
        if (!mTrack || !mTrack->track) continue;

        const bool muted = mTrack->isMuted();
        const bool soloed = mTrack->isSolo();
        if (muted || (anySolo && !soloed)) continue;

        const float gain = mTrack->getGain();
        if (gain <= 0.0f) continue;

        std::fill_n(scratchLeft_.begin(), framesToRender, 0.0f);
        std::fill_n(scratchRight_.begin(), framesToRender, 0.0f);

        mTrack->track->renderStereo(
            startFrame,
            framesToRender,
            std::span<float>(scratchLeft_.data(), framesToRender),
            std::span<float>(scratchRight_.data(), framesToRender)
        );

        const PanGains panGains = computeConstantPowerPan(mTrack->getPan());
        const float leftScale = gain * panGains.left;
        const float rightScale = gain * panGains.right;

        for (std::size_t i = 0; i < framesToRender; ++i) {
            masterLeft[i] += scratchLeft_[i] * leftScale;
            masterRight[i] += scratchRight_[i] * rightScale;
        }
    }
}

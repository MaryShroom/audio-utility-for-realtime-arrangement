#include "AudioClip.hpp"
#include "AudioClipData.hpp"
#include "AudioTrack.hpp"
#include "AutomationLane.hpp"
#include "effects/OnePoleFilter.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <numbers>
#include <vector>

namespace {
void applyStereoPan(
    std::span<float> left,
    std::span<float> right,
    std::size_t count,
    float pan // -1.0 = left, 0.0 = center, +1.0 = right
) noexcept {
    const float clampedPan = std::clamp(pan, -1.0f, 1.0f);
    // Map [-1, 1] -> [0, pi/2] for constant-power panning
    const float angle = (clampedPan + 1.0f) * 0.25f * std::numbers::pi_v<float>;
    const float gainL = std::cos(angle);
    const float gainR = std::sin(angle);

    for (std::size_t i = 0; i < count; ++i) {
        left[i] *= gainL;
        right[i] *= gainR;
    }
}
} // namespace

int main() {
    constexpr unsigned int kSampleRate = 48000;
    constexpr std::size_t kBlockFrames = 512;

    const AudioClipData clipData = AudioClipData::loadFromWavFile("phase4_capture_test.wav", kSampleRate);
    if (clipData.empty() || clipData.frameCount() == 0) {
        std::cerr << "Need phase4_capture_test.wav to test track + filter automation.\n";
        return 1;
    }

    AudioClip clip{
        .data = &clipData,
        .timelineStartFrame = 0,
        .sourceOffsetFrame = 0,
        .lengthFrames = std::min<std::size_t>(clipData.frameCount(), kSampleRate * 2), // 2s
        .fadeInFrames = 240,
        .fadeOutFrames = 240,
        .fadeCurve = FadeCurve::Cosine
    };

    AudioTrack track("AutomatedTrack");
    track.addClip(clip);

    OnePoleFilter filter;
    filter.prepare(static_cast<double>(kSampleRate), kBlockFrames);
    filter.setMode(FilterMode::LowPass);

    // 1. Gain automation: ramp 0.2 -> 1.0 over first 1s, then hold 0.5
    AutomationLane gainLane("track.gain", 1.0f);
    gainLane.addOrSetPoint(0, 0.2f);
    gainLane.addOrSetPoint(kSampleRate, 1.0f);
    gainLane.addOrSetPoint(kSampleRate * 2, 0.5f);

    // 2. Pan automation: sweep left (-0.8) -> right (+0.8) across 2s
    AutomationLane panLane("track.pan", 0.0f);
    panLane.addOrSetPoint(0, -0.8f);
    panLane.addOrSetPoint(kSampleRate * 2, 0.8f);

    // 3. Filter cutoff automation: sweep 400 Hz -> 4000 Hz across 2s
    AutomationLane cutoffLane("filter.cutoffHz", 1200.0f);
    cutoffLane.addOrSetPoint(0, 400.0f);
    cutoffLane.addOrSetPoint(kSampleRate * 2, 4000.0f);

    std::vector<float> left(kBlockFrames, 0.0f);
    std::vector<float> right(kBlockFrames, 0.0f);
    std::vector<float> gainCurve(kBlockFrames, 1.0f);

    const std::size_t totalFrames = clip.lengthFrames;
    for (std::size_t frame = 0; frame < totalFrames; frame += kBlockFrames) {
        const std::size_t n = std::min(kBlockFrames, totalFrames - frame);
        std::fill(left.begin(), left.end(), 0.0f);
        std::fill(right.begin(), right.end(), 0.0f);

        track.renderStereo(frame, n, left, right);

        gainLane.evaluateBlock(frame, n, gainCurve);
        for (std::size_t i = 0; i < n; ++i) {
            left[i] *= gainCurve[i];
            right[i] *= gainCurve[i];
        }

        const float panVal = panLane.valueAtFrame(frame);
        applyStereoPan(left, right, n, panVal);

        const float cutoffVal = std::clamp(cutoffLane.valueAtFrame(frame), 20.0f, 18000.0f);
        filter.setCutoffHz(cutoffVal);
        filter.process(std::span<float>(left).first(n), std::span<float>(right).first(n));

        if ((frame / kBlockFrames) % 20 == 0) {
            std::cout << "frame=" << frame
                      << " | gain=" << gainCurve[0]
                      << " | pan=" << panVal
                      << " | cutoff=" << cutoffVal
                      << " | L[0]=" << left[0]
                      << " R[0]=" << right[0] << '\n';
        }
    }

    return 0;
}

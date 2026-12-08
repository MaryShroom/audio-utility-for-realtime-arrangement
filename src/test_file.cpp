#include "AudioClip.hpp"
#include "AudioTrack.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <numbers>
#include <optional>
#include <vector>

int main() {
    constexpr unsigned int kSampleRate = 48000;

    // Build synthetic stereo buffer in AudioClipData format if you have a setter/constructor,
    // or load a short WAV file via AudioClipData::loadFromWavFile(...).
    const AudioClipData sourceData = AudioClipData::loadFromWavFile("phase4_capture_test.wav", kSampleRate);
    if (sourceData.empty() || sourceData.frameCount() < 2400) {
        std::cerr << "Need a WAV file with at least 2400 frames (e.g. phase4_capture_test.wav) to run clip edit test.\n";
        return 1;
    }

    const std::size_t originalSourceFrames = sourceData.frameCount();

    AudioClip clip{
        .data = &sourceData,
        .timelineStartFrame = 0,
        .sourceOffsetFrame = 0,
        .lengthFrames = std::min<std::size_t>(originalSourceFrames, 24000), // 0.5s
        .fadeInFrames = 240,
        .fadeOutFrames = 240,
        .fadeCurve = FadeCurve::Cosine
    };

    // 1. Trim start & end
    const bool trimmedStart = clip.trimStartTo(480);
    const bool trimmedEnd = clip.trimEndTo(12000);
    std::cout << "Trim start=" << trimmedStart << ", trim end=" << trimmedEnd
              << " -> start=" << clip.timelineStartFrame
              << ", offset=" << clip.sourceOffsetFrame
              << ", len=" << clip.lengthFrames << '\n';

    // 2. Split at frame 6000
    std::optional<AudioClip> rightClip = clip.splitAt(6000);
    std::cout << "Split at 6000 -> " << (rightClip.has_value() ? "OK" : "FAIL") << '\n';
    if (rightClip) {
        rightClip->fadeInFrames = 240;
        rightClip->fadeOutFrames = 240;
        rightClip->fadeCurve = FadeCurve::Linear;
    }

    // 3. Duplicate left clip to timeline frame 15000
    AudioClip dupClip = clip.duplicate(15000);

    // 4. Render a block covering start, split boundary, and duplicate
    AudioTrack track("EditTestTrack");
    track.addClip(clip);
    if (rightClip) {
        track.addClip(*rightClip);
    }
    track.addClip(dupClip);

    constexpr std::size_t kBlockFrames = 512;
    std::vector<float> left(kBlockFrames, 0.0f);
    std::vector<float> right(kBlockFrames, 0.0f);

    // Check fade-in start on `clip` (timelineStartFrame = 480)
    track.renderStereo(480, 4, left, right);
    std::cout << "Fade-in start samples L[0..3]: "
              << left[0] << ", " << left[1] << ", " << left[2] << ", " << left[3] << '\n';

    // Confirm underlying AudioClipData frame count never changed
    std::cout << "Source frames before/after: "
              << originalSourceFrames << " / " << sourceData.frameCount() << '\n';

    return 0;
}

#pragma once

// Decoded interleaved float PCM (move-only). loadFromWavFile() throws; a sample-rate mismatch only warns.

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>
#include <optional>

class AudioClipData {
public:
    AudioClipData() = default;
    static AudioClipData loadFromWavFile(
        const std::string& path,
        std::optional<std::uint32_t> expectedSampleRate = std::nullopt
    );

    AudioClipData(const AudioClipData&) = delete;
    AudioClipData& operator=(const AudioClipData&) = delete;
    AudioClipData(AudioClipData&&) noexcept = default;
    AudioClipData& operator=(AudioClipData&&) noexcept = default;

    // File name with extension, without the folder. Empty if the audio did not come from a file.
    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    [[nodiscard]] bool empty() const noexcept { return samples_.empty() || channels_ == 0; }
    [[nodiscard]] std::uint32_t sampleRate() const noexcept { return sampleRate_; }
    [[nodiscard]] std::uint32_t channels() const noexcept { return channels_; }
    [[nodiscard]] std::size_t frameCount() const noexcept { return frameCount_; }

    [[nodiscard]] const std::vector<float>& samples() const noexcept { return samples_; }

    [[nodiscard]] float sampleAt(std::size_t frame, unsigned int channel) const noexcept {
        if (frame >= frameCount_ || channel >= channels_) {
            return 0.0f;
        }
        return samples_[frame * static_cast<std::size_t>(channels_) + static_cast<std::size_t>(channel)];
    }

    static AudioClipData fromInterleavedSamples(
        std::vector<float> samples,
        std::uint32_t channels,
        std::uint32_t sampleRate
    ) noexcept {
        AudioClipData out;
        if (channels == 0 || sampleRate == 0) return out;
        const std::size_t ch = static_cast<std::size_t>(channels);
        const std::size_t frames = samples.size() / ch;
        if (frames == 0) return out;
        samples.resize(frames * ch);
        out.samples_ = std::move(samples);
        out.channels_ = channels;
        out.sampleRate_ = sampleRate;
        out.frameCount_ = frames;
        return out;
    }

private:
    std::string name_;
    std::vector<float> samples_;
    std::uint32_t sampleRate_{0};
    std::uint32_t channels_{0};
    std::size_t frameCount_{0};
};

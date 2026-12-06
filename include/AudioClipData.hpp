#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

class AudioClipData {
public:
    AudioClipData() = default;
    static AudioClipData loadFromWavFile(const std::string& filePath);

    AudioClipData(const AudioClipData&) = delete;
    AudioClipData& operator=(const AudioClipData&) = delete;
    AudioClipData(AudioClipData&&) noexcept = default;
    AudioClipData& operator=(AudioClipData&&) noexcept = default;

    [[nodiscard]] bool empty() const noexcept { return samples_.empty() || channels_ == 0; }
    [[nodiscard]] unsigned int sampleRate() const noexcept { return sampleRate_; }
    [[nodiscard]] unsigned int channels() const noexcept { return channels_; }
    [[nodiscard]] std::size_t frameCount() const noexcept { return frameCount_; }

    [[nodiscard]] std::span<const float> samples() const noexcept { return samples_; }

    [[nodiscard]] float sampleAt(std::size_t frame, unsigned int channel) const noexcept {
        if (frame >= frameCount_ || channel >= channels_) {
            return 0.0f;
        }
        return samples_[frame * static_cast<std::size_t>(channels_) + static_cast<std::size_t>(channel)];
    }

private:
    std::vector<float> samples_;
    unsigned int sampleRate_{0};
    unsigned int channels_{0};
    std::size_t frameCount_{0};
};

#include "AudioClipData.hpp"

#include "dr_wav.h"

#include <limits>
#include <stdexcept>
#include <iostream>
#include <filesystem>

AudioClipData AudioClipData::loadFromWavFile(
    const std::string& path,
    std::optional<std::uint32_t> expectedSampleRate
) {
    unsigned int channels = 0;
    unsigned int sampleRate = 0;
    drwav_uint64 totalFrames = 0;

    float* rawSamples = drwav_open_file_and_read_pcm_frames_f32(
        path.c_str(),
        &channels,
        &sampleRate,
        &totalFrames,
        nullptr
    );

    if (rawSamples == nullptr) {
        throw std::runtime_error("Failed to load WAV file: " + path);
    }

    if (channels == 0 || sampleRate == 0 || totalFrames == 0) {
        drwav_free(rawSamples, nullptr);
        throw std::runtime_error("Invalid or empty WAV audio data: " + path);
    }

    const drwav_uint64 totalSampleCount64 = totalFrames * static_cast<drwav_uint64>(channels);
    if (totalSampleCount64 > static_cast<drwav_uint64>(std::numeric_limits<std::size_t>::max())) {
        drwav_free(rawSamples, nullptr);
        throw std::runtime_error("WAV file exceeds addressable memory: " + path);
    }

    AudioClipData clip;
    clip.name_ = std::filesystem::path(path).filename().string();
    clip.sampleRate_ = sampleRate;
    clip.channels_ = channels;
    clip.frameCount_ = static_cast<std::size_t>(totalFrames);

    const std::size_t totalSamples = static_cast<std::size_t>(totalSampleCount64);
    clip.samples_.assign(rawSamples, rawSamples + totalSamples);

    drwav_free(rawSamples, nullptr);

    if (expectedSampleRate.has_value() && clip.sampleRate_ != *expectedSampleRate)
        std::cerr << "[Warning] Clip '" << path << "' has sample rate " << clip.sampleRate_
                  << " Hz, expected " << *expectedSampleRate
                  << " Hz (playback pitch/speed may differ without resampling).\n";

    return clip;
}

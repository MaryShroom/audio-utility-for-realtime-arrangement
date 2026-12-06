#include "AudioClipData.hpp"

#include "dr_wav.h"

#include <limits>
#include <stdexcept>

AudioClipData AudioClipData::loadFromWavFile(const std::string& filePath) {
    unsigned int channels = 0;
    unsigned int sampleRate = 0;
    drwav_uint64 totalFrames = 0;

    float* rawSamples = drwav_open_file_and_read_pcm_frames_f32(
        filePath.c_str(),
        &channels,
        &sampleRate,
        &totalFrames,
        nullptr
    );

    if (rawSamples == nullptr) {
        throw std::runtime_error("Failed to load WAV file: " + filePath);
    }

    if (channels == 0 || sampleRate == 0 || totalFrames == 0) {
        drwav_free(rawSamples, nullptr);
        throw std::runtime_error("Invalid or empty WAV audio data: " + filePath);
    }

    const drwav_uint64 totalSampleCount64 = totalFrames * static_cast<drwav_uint64>(channels);
    if (totalSampleCount64 > static_cast<drwav_uint64>(std::numeric_limits<std::size_t>::max())) {
        drwav_free(rawSamples, nullptr);
        throw std::runtime_error("WAV file exceeds addressable memory: " + filePath);
    }

    AudioClipData clip;
    clip.sampleRate_ = sampleRate;
    clip.channels_ = channels;
    clip.frameCount_ = static_cast<std::size_t>(totalFrames);

    const std::size_t totalSamples = static_cast<std::size_t>(totalSampleCount64);
    clip.samples_.assign(rawSamples, rawSamples + totalSamples);

    drwav_free(rawSamples, nullptr);
    return clip;
}

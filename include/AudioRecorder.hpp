#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <span>
#include <string>
#include <thread>

// Fixed-capacity lock-free Single-Producer Single-Consumer ring buffer.
// Capacity must be a power of two; one slot is kept empty to distinguish full vs. empty.
template <typename T, std::size_t Capacity>
class SpscRingBuffer {
    static_assert(Capacity >= 2, "Capacity must be at least 2");
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two");

public:
    SpscRingBuffer() = default;

    // Only while neither producer nor consumer is running.
    void clear() noexcept {
        head_.store(0, std::memory_order_relaxed);
        tail_.store(0, std::memory_order_release);
    }

    [[nodiscard]] std::size_t capacity() const noexcept {
        return Capacity - 1;
    }

    [[nodiscard]] std::size_t sizeApprox() const noexcept {
        const std::size_t h = head_.load(std::memory_order_acquire);
        const std::size_t t = tail_.load(std::memory_order_acquire);
        return (h >= t) ? (h - t) : (Capacity - t + h);
    }

    // Producer-only: pushes up to `input.size()` elements without allocating or locking.
    [[nodiscard]] std::size_t push(std::span<const T> input) noexcept {
        const std::size_t h = head_.load(std::memory_order_relaxed);
        const std::size_t t = tail_.load(std::memory_order_acquire);

        const std::size_t freeSlots = (t > h) ? (t - h - 1) : (Capacity - h + t - 1);
        const std::size_t toWrite = std::min(input.size(), freeSlots);
        if (toWrite == 0) {
            return 0;
        }

        const std::size_t firstPart = std::min(toWrite, Capacity - h);
        std::copy_n(input.data(), firstPart, buffer_.data() + h);

        const std::size_t secondPart = toWrite - firstPart;
        if (secondPart > 0) {
            std::copy_n(input.data() + firstPart, secondPart, buffer_.data());
        }

        const std::size_t nextHead = (h + toWrite) & (Capacity - 1);
        head_.store(nextHead, std::memory_order_release);
        return toWrite;
    }

    // Consumer-only: pops up to `output.size()` elements.
    [[nodiscard]] std::size_t pop(std::span<T> output) noexcept {
        const std::size_t h = head_.load(std::memory_order_acquire);
        const std::size_t t = tail_.load(std::memory_order_relaxed);

        const std::size_t available = (h >= t) ? (h - t) : (Capacity - t + h);
        const std::size_t toRead = std::min(output.size(), available);
        if (toRead == 0) {
            return 0;
        }

        const std::size_t firstPart = std::min(toRead, Capacity - t);
        std::copy_n(buffer_.data() + t, firstPart, output.data());

        const std::size_t secondPart = toRead - firstPart;
        if (secondPart > 0) {
            std::copy_n(buffer_.data(), secondPart, output.data() + firstPart);
        }

        const std::size_t nextTail = (t + toRead) & (Capacity - 1);
        tail_.store(nextTail, std::memory_order_release);
        return toRead;
    }

    // Producer-only: pushes whole frames of `frameStride` elements; returns elements pushed.
    [[nodiscard]] std::size_t pushFrames(std::span<const T> input, std::size_t frameStride) noexcept {
        if (frameStride == 0 || input.empty()) {
            return 0;
        }

        const std::size_t h = head_.load(std::memory_order_relaxed);
        const std::size_t t = tail_.load(std::memory_order_acquire);

        const std::size_t freeSlots = (t > h) ? (t - h - 1) : (Capacity - h + t - 1);
        const std::size_t maxElements = std::min(input.size(), freeSlots);
        const std::size_t toWrite = (maxElements / frameStride) * frameStride;
        if (toWrite == 0) {
            return 0;
        }

        const std::size_t firstPart = std::min(toWrite, Capacity - h);
        std::copy_n(input.data(), firstPart, buffer_.data() + h);

        const std::size_t secondPart = toWrite - firstPart;
        if (secondPart > 0) {
            std::copy_n(input.data() + firstPart, secondPart, buffer_.data());
        }

        const std::size_t nextHead = (h + toWrite) & (Capacity - 1);
        head_.store(nextHead, std::memory_order_release);
        return toWrite;
    }

    // Consumer-only: pops whole frames of `frameStride` elements; returns elements popped.
    [[nodiscard]] std::size_t popFrames(std::span<T> output, std::size_t frameStride) noexcept {
        if (frameStride == 0 || output.empty()) {
            return 0;
        }

        const std::size_t h = head_.load(std::memory_order_acquire);
        const std::size_t t = tail_.load(std::memory_order_relaxed);

        const std::size_t available = (h >= t) ? (h - t) : (Capacity - t + h);
        const std::size_t maxElements = std::min(output.size(), available);
        const std::size_t toRead = (maxElements / frameStride) * frameStride;
        if (toRead == 0) {
            return 0;
        }

        const std::size_t firstPart = std::min(toRead, Capacity - t);
        std::copy_n(buffer_.data() + t, firstPart, output.data());

        const std::size_t secondPart = toRead - firstPart;
        if (secondPart > 0) {
            std::copy_n(buffer_.data(), secondPart, output.data() + firstPart);
        }

        const std::size_t nextTail = (t + toRead) & (Capacity - 1);
        tail_.store(nextTail, std::memory_order_release);
        return toRead;
    }

private:
    alignas(64) std::atomic<std::size_t> head_{0};
    alignas(64) std::atomic<std::size_t> tail_{0};
    alignas(64) std::array<T, Capacity> buffer_{};
};

// Streams interleaved float samples from an SPSC ring buffer to a 32-bit IEEE float WAV file
// on a dedicated std::jthread so the real-time thread never touches disk.
class WavRecorder {
public:
    static constexpr std::size_t kRingCapacity = 1u << 19; // 524,287 samples (~5.4s stereo @ 48kHz)

    WavRecorder() = default;
    ~WavRecorder() { stop(); }

    WavRecorder(const WavRecorder&) = delete;
    WavRecorder& operator=(const WavRecorder&) = delete;

    bool start(const std::string& filePath, unsigned int sampleRate, unsigned int channels) {
        stop();

        if (filePath.empty() || sampleRate == 0 || channels == 0) {
            return false;
        }

        out_.open(filePath, std::ios::binary | std::ios::trunc);
        if (!out_.is_open()) {
            return false;
        }

        sampleRate_ = sampleRate;
        channels_ = channels;
        dataBytesWritten_.store(0, std::memory_order_release);
        droppedSamples_.store(0, std::memory_order_relaxed);
        ring_.clear();

        writeWavHeaderPlaceholder();
        if (!out_.good()) {
            out_.close();
            return false;
        }

        recording_.store(true, std::memory_order_release);
        writerThread_ = std::jthread([this](std::stop_token st) {
            writerLoop(st);
        });
        return true;
    }

    void stop() {
        if (!recording_.exchange(false, std::memory_order_acq_rel) && !writerThread_.joinable()) {
            if (out_.is_open()) {
                finalizeWavHeader();
                out_.close();
            }
            return;
        }

        if (writerThread_.joinable()) {
            writerThread_.request_stop();
            writerThread_.join();
        }

        drainRemainingSamples();

        if (out_.is_open()) {
            finalizeWavHeader();
            out_.close();
        }
    }

    // Real-time safe: pushes interleaved samples into the SPSC ring buffer.
    void pushSamples(std::span<const float> interleavedSamples) noexcept {
        if (!recording_.load(std::memory_order_acquire) || interleavedSamples.empty() || channels_ == 0) {
            return;
        }
        const std::size_t ch = static_cast<std::size_t>(channels_);
        const std::size_t alignedSize = (interleavedSamples.size() / ch) * ch;
        if (alignedSize == 0) return;

        const std::size_t pushed = ring_.pushFrames(interleavedSamples.first(alignedSize), ch);
        const std::size_t alignedPushed = (pushed / ch) * ch;
        if (alignedPushed < alignedSize) {
            droppedSamples_.fetch_add(alignedSize - alignedPushed, std::memory_order_relaxed);
        }
    }

    [[nodiscard]] bool isRecording() const noexcept {
        return recording_.load(std::memory_order_acquire);
    }

    [[nodiscard]] std::uint64_t recordedFrames() const noexcept {
        if (channels_ == 0) return 0;
        const std::uint64_t bytes = dataBytesWritten_.load(std::memory_order_acquire);
        return bytes / (sizeof(float) * static_cast<std::uint64_t>(channels_));
    }

    [[nodiscard]] std::size_t droppedSamples() const noexcept {
        return droppedSamples_.load(std::memory_order_relaxed);
    }

private:
    static void writeLe16(std::array<std::uint8_t, 44>& hdr, std::size_t offset, std::uint16_t val) noexcept {
        hdr[offset + 0] = static_cast<std::uint8_t>(val & 0xFFu);
        hdr[offset + 1] = static_cast<std::uint8_t>((val >> 8) & 0xFFu);
    }

    static void writeLe32(std::array<std::uint8_t, 44>& hdr, std::size_t offset, std::uint32_t val) noexcept {
        hdr[offset + 0] = static_cast<std::uint8_t>(val & 0xFFu);
        hdr[offset + 1] = static_cast<std::uint8_t>((val >> 8) & 0xFFu);
        hdr[offset + 2] = static_cast<std::uint8_t>((val >> 16) & 0xFFu);
        hdr[offset + 3] = static_cast<std::uint8_t>((val >> 24) & 0xFFu);
    }

    void writeWavHeaderPlaceholder() {
        std::array<std::uint8_t, 44> hdr{};
        std::memcpy(&hdr[0], "RIFF", 4);
        writeLe32(hdr, 4, 36);
        std::memcpy(&hdr[8], "WAVE", 4);
        std::memcpy(&hdr[12], "fmt ", 4);
        writeLe32(hdr, 16, 16); // PCM/IEEE float fmt chunk size
        writeLe16(hdr, 20, 3);  // WAVE_FORMAT_IEEE_FLOAT
        const std::uint16_t ch = static_cast<std::uint16_t>(channels_);
        const std::uint32_t sr = sampleRate_;
        const std::uint16_t bitsPerSample = 32;
        const std::uint16_t blockAlign = static_cast<std::uint16_t>(ch * (bitsPerSample / 8));
        const std::uint32_t byteRate = sr * blockAlign;
        writeLe16(hdr, 22, ch);
        writeLe32(hdr, 24, sr);
        writeLe32(hdr, 28, byteRate);
        writeLe16(hdr, 32, blockAlign);
        writeLe16(hdr, 34, bitsPerSample);
        std::memcpy(&hdr[36], "data", 4);
        writeLe32(hdr, 40, 0);

        out_.seekp(0);
        out_.write(reinterpret_cast<const char*>(hdr.data()), static_cast<std::streamsize>(hdr.size()));
    }

    void finalizeWavHeader() {
        const std::uint64_t bytes = dataBytesWritten_.load(std::memory_order_acquire);
        const std::uint32_t dataSize = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(bytes, 0xFFFFFFFFu - 36u)
        );
        const std::uint32_t riffSize = 36u + dataSize;

        std::uint8_t riffBuf[4]{};
        std::uint8_t dataBuf[4]{};
        riffBuf[0] = static_cast<std::uint8_t>(riffSize & 0xFFu);
        riffBuf[1] = static_cast<std::uint8_t>((riffSize >> 8) & 0xFFu);
        riffBuf[2] = static_cast<std::uint8_t>((riffSize >> 16) & 0xFFu);
        riffBuf[3] = static_cast<std::uint8_t>((riffSize >> 24) & 0xFFu);

        dataBuf[0] = static_cast<std::uint8_t>(dataSize & 0xFFu);
        dataBuf[1] = static_cast<std::uint8_t>((dataSize >> 8) & 0xFFu);
        dataBuf[2] = static_cast<std::uint8_t>((dataSize >> 16) & 0xFFu);
        dataBuf[3] = static_cast<std::uint8_t>((dataSize >> 24) & 0xFFu);

        out_.clear();   // a failed write would otherwise make seekp/write do nothing
        out_.seekp(4);
        out_.write(reinterpret_cast<const char*>(riffBuf), 4);
        out_.seekp(40);
        out_.write(reinterpret_cast<const char*>(dataBuf), 4);
        out_.flush();
    }

    void writeChunk(std::span<const float> chunk) {
        if (chunk.empty()) return;
        if (out_.good()) {
            out_.write(reinterpret_cast<const char*>(chunk.data()),
                       static_cast<std::streamsize>(chunk.size() * sizeof(float)));
        }
        if (!out_.good()) {
            droppedSamples_.fetch_add(chunk.size(), std::memory_order_relaxed);
            return;
        }
        dataBytesWritten_.fetch_add(chunk.size() * sizeof(float), std::memory_order_release);
    }

    void drainRemainingSamples() {
        std::array<float, 4096> chunk{};
        while (true) {
            const std::size_t n = ring_.popFrames(chunk, static_cast<std::size_t>(channels_));
            if (n == 0) break;
            writeChunk(std::span<const float>(chunk).first(n));
        }
    }

    void writerLoop(std::stop_token st) {
        std::array<float, 4096> chunk{};
        while (!st.stop_requested()) {
            const std::size_t n = ring_.popFrames(chunk, static_cast<std::size_t>(channels_));
            if (n > 0) {
                writeChunk(std::span<const float>(chunk).first(n));
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        }
    }

    SpscRingBuffer<float, kRingCapacity> ring_;
    std::ofstream out_;
    std::jthread writerThread_;

    unsigned int sampleRate_{48000};
    unsigned int channels_{2};
    std::atomic<std::uint64_t> dataBytesWritten_{0};

    std::atomic<bool> recording_{false};
    std::atomic<std::size_t> droppedSamples_{0};
};

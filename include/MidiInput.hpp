#pragma once

// ALSA sequencer input. Its reader thread is the only producer of the SPSC MidiEventQueue.

#include <alsa/asoundlib.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <thread>

enum class MidiEventType : std::uint8_t {
    NoteOff,
    NoteOn,
    ControlChange,
    PitchBend      // data1 = low 7 bits, data2 = high 7 bits of the 14-bit value (8192 = centre)
};

struct MidiEvent {
    MidiEventType type{MidiEventType::NoteOff};
    std::uint8_t channel{0};      // 0..15
    std::uint8_t data1{0};        // note pitch (0..127) or CC number (0..127)
    std::uint8_t data2{0};        // velocity (0..127) or CC value (0..127)
    std::size_t sampleOffset{0};  // offset within current audio block
    std::uint16_t source{0};      // where the event came from: (ALSA client << 8) | port (a controller has one port per input), 0 when not known
};

[[nodiscard]] inline std::optional<MidiEvent> parseMidiBytes(
    std::span<const std::uint8_t> bytes,
    std::size_t sampleOffset = 0
) noexcept {
    if (bytes.size() < 3) return std::nullopt;

    const std::uint8_t status = bytes[0];
    const std::uint8_t msgType = static_cast<std::uint8_t>(status & 0xF0u);
    const std::uint8_t channel = static_cast<std::uint8_t>(status & 0x0Fu);
    const std::uint8_t d1 = static_cast<std::uint8_t>(bytes[1] & 0x7Fu);
    const std::uint8_t d2 = static_cast<std::uint8_t>(bytes[2] & 0x7Fu);

    if (msgType == 0x90u) {
        return MidiEvent{
            .type = (d2 == 0) ? MidiEventType::NoteOff : MidiEventType::NoteOn,
            .channel = channel,
            .data1 = d1,
            .data2 = d2,
            .sampleOffset = sampleOffset
        };
    }

    if (msgType == 0x80u) {
        return MidiEvent{
            .type = MidiEventType::NoteOff,
            .channel = channel,
            .data1 = d1,
            .data2 = d2,
            .sampleOffset = sampleOffset
        };
    }

    if (msgType == 0xB0u) {
        return MidiEvent{
            .type = MidiEventType::ControlChange,
            .channel = channel,
            .data1 = d1,
            .data2 = d2,
            .sampleOffset = sampleOffset
        };
    }

    if (msgType == 0xE0u) {
        return MidiEvent{
            .type = MidiEventType::PitchBend,
            .channel = channel,
            .data1 = d1,
            .data2 = d2,
            .sampleOffset = sampleOffset
        };
    }

    return std::nullopt;
}

template <std::size_t Capacity = 256>
class MidiEventQueue {
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two");

public:
    bool push(const MidiEvent& event) noexcept {
        const std::size_t tail = tail_.load(std::memory_order_relaxed);
        const std::size_t next = (tail + 1) & (Capacity - 1);
        if (next == head_.load(std::memory_order_acquire)) return false; // Queue full; drop rather than block/allocate

        buffer_[tail] = event;
        tail_.store(next, std::memory_order_release);
        return true;
    }

    bool pop(MidiEvent& out) noexcept {
        const std::size_t head = head_.load(std::memory_order_relaxed);
        if (head == tail_.load(std::memory_order_acquire)) return false;

        out = buffer_[head];
        head_.store((head + 1) & (Capacity - 1), std::memory_order_release);
        return true;
    }

    // Only while neither producer nor consumer is running.
    void clear() noexcept {
        head_.store(0, std::memory_order_relaxed);
        tail_.store(0, std::memory_order_release);
    }

private:
    std::array<MidiEvent, Capacity> buffer_{};
    alignas(64) std::atomic<std::size_t> head_{0};
    alignas(64) std::atomic<std::size_t> tail_{0};
};

class MidiInput {
public:
    MidiInput() = default;
    ~MidiInput();

    MidiInput(const MidiInput&) = delete;
    MidiInput& operator=(const MidiInput&) = delete;

    // Opens an ALSA sequencer input port (virtual port if connectSource is empty).
    bool open(const std::string& clientName = "AURA MIDI In",
              const std::string& portName = "Input",
              const std::string& connectSource = "");
    void close() noexcept;

    [[nodiscard]] bool isOpen() const noexcept { return running_.load(std::memory_order_acquire); }
    // Our sequencer client and port: what a controller is connected to (see MidiPorts).
    [[nodiscard]] int clientId() const noexcept { return seq_ != nullptr ? snd_seq_client_id(seq_) : -1; }
    [[nodiscard]] int portId() const noexcept { return portId_; }
    // Called from the reading thread after a batch of events was queued (not from the audio thread): the UI uses it to
    // wake up at once instead of at its next idle timeout. Set before open(); it must be quick and thread-safe.
    void setWakeCallback(std::function<void()> wake) { wake_ = std::move(wake); }
    [[nodiscard]] bool popEvent(MidiEvent& out) noexcept { return queue_.pop(out); }

private:
    void pollLoop();
    void handleSeqEvent(const snd_seq_event_t* ev) noexcept;

    snd_seq_t* seq_{nullptr};
    int portId_{-1};
    std::atomic<bool> running_{false};
    std::thread pollThread_;
    MidiEventQueue<256> queue_;
    std::function<void()> wake_;
};

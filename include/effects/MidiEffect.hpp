#pragma once

#include "MidiInput.hpp"

#include <atomic>
#include <cstddef>
#include <span>

struct MidiBlockContext {
    double blockStartBeat{0.0};
    double blockEndBeat{0.0};
    std::size_t blockFrames{0};
    bool playing{false};
};

class MidiEffect {
public:
    virtual ~MidiEffect() = default;

    // Called on setup/control thread to configure sample rate and preallocate buffers.
    virtual void prepare(double sampleRate, std::size_t maxBlockFrames) = 0;

    // Forgets held and sounding notes without sending anything and without allocating.
    virtual void reset() noexcept = 0;

    // Real-time audio thread. Reads `in` (sorted by sampleOffset) and writes to `out`,
    // returning how many events were written. `in` and `out` must not overlap.
    // The output is also sorted, NoteOff first at equal offsets, offsets < blockFrames.
    // A block can produce events with no input (an arpeggiator stepping a held chord).
    // Must perform zero heap allocations and zero locks.
    [[nodiscard]] virtual std::size_t process(
        std::span<const MidiEvent> in,
        std::span<MidiEvent> out,
        const MidiBlockContext& context
    ) noexcept = 0;

    // Audio thread. Writes a NoteOff for every note this effect still has sounding, then
    // resets. The host calls it on stop, bypass or removal, so no note gets stuck.
    [[nodiscard]] virtual std::size_t flush(std::span<MidiEvent> out) noexcept = 0;

    // When bypassed, the host calls flush() once, then passes notes straight through
    // without calling process().
    void setBypassed(bool bypassed) noexcept {
        bypassed_.store(bypassed, std::memory_order_release);
    }

    [[nodiscard]] bool isBypassed() const noexcept {
        return bypassed_.load(std::memory_order_acquire);
    }

private:
    std::atomic<bool> bypassed_{false};
};

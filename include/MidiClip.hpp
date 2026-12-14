#pragma once

#include "MidiInput.hpp"
#include "Transport.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>
#include <array>
#include <atomic>
#include <span>
#include <utility>

struct MidiNote {
    std::uint8_t pitch{60};       // 0..127
    std::uint8_t velocity{100};    // 1..127 (0 treated as NoteOff)
    std::uint8_t channel{0};       // 0..15
    double startBeat{0.0};         // beat relative to clip start
    double durationBeats{0.25};    // length in quarter-note beats
};

class MidiClip {
public:
    MidiClip() = default;

    explicit MidiClip(double clipStartBeat, double clipOffsetBeats = 0.0) noexcept
        : clipStartBeat_(clipStartBeat), clipOffsetBeats_(clipOffsetBeats) {}

    void addNote(MidiNote note) {
        notes_.push_back(note);
    }

    void clearNotes() noexcept {
        notes_.clear();
    }

    void setClipStartBeat(double beat) noexcept { clipStartBeat_ = beat; }
    void setClipOffsetBeats(double beat) noexcept { clipOffsetBeats_ = beat; }

    [[nodiscard]] double clipStartBeat() const noexcept { return clipStartBeat_; }
    [[nodiscard]] double clipOffsetBeats() const noexcept { return clipOffsetBeats_; }
    [[nodiscard]] const std::vector<MidiNote>& notes() const noexcept { return notes_; }

    // Editing access for the piano roll. UI thread only: do NOT call while the
    // audio thread is reading this clip (live playback needs a safe hand-off first).
    [[nodiscard]] std::vector<MidiNote>& notesMutable() noexcept { return notes_; }

    void removeNote(std::size_t index) noexcept {
        if (index < notes_.size()) {
            notes_.erase(notes_.begin() + static_cast<std::ptrdiff_t>(index));
        }
    }

private:
    std::vector<MidiNote> notes_;
    double clipStartBeat_{0.0};
    double clipOffsetBeats_{0.0};
};

struct ScheduledMidiEvent {
    MidiEvent event{};
    double timelineBeat{0.0};
};

struct MidiClipSnapshot {
    std::vector<MidiNote> notes;
    double clipStartBeat{0.0};
    double clipOffsetBeats{0.0};
};

class MidiClipScheduler {
public:
    [[nodiscard]] static std::size_t collectBlockEvents(
        const MidiClip& clip,
        const Transport& transport,
        std::size_t blockStartFrame,
        std::size_t blockFrames,
        double sampleRate,
        std::span<MidiEvent> outEvents
    ) noexcept {
        return collectFromNotes(
            clip.notes(),
            clip.clipStartBeat(),
            clip.clipOffsetBeats(),
            transport,
            blockStartFrame,
            blockFrames,
            sampleRate,
            outEvents
        );
    }

    [[nodiscard]] static std::size_t collectBlockEventsFromSnapshot(
        const MidiClipSnapshot& clip,
        const Transport& transport,
        std::size_t blockStartFrame,
        std::size_t blockFrames,
        double sampleRate,
        std::span<MidiEvent> outEvents
    ) noexcept {
        return collectFromNotes(
            clip.notes,
            clip.clipStartBeat,
            clip.clipOffsetBeats,
            transport,
            blockStartFrame,
            blockFrames,
            sampleRate,
            outEvents
        );
    }

private:
    [[nodiscard]] static std::size_t collectFromNotes(
        std::span<const MidiNote> notes,
        double clipStart,
        double clipOffset,
        const Transport& transport,
        std::size_t blockStartFrame,
        std::size_t blockFrames,
        double sampleRate,
        std::span<MidiEvent> outEvents
    ) noexcept {
        if (!transport.isPlaying() || blockFrames == 0 || sampleRate <= 0.0 || outEvents.empty()) {
            return 0;
        }

        const double blockStartBeat = transport.framesToBeats(blockStartFrame, sampleRate);
        const double blockEndBeat = transport.framesToBeats(blockStartFrame + blockFrames, sampleRate);
        if (blockEndBeat <= blockStartBeat) return 0;

        std::size_t written = 0;

        auto emitAtBeat = [&](double beat, MidiEventType type, std::uint8_t pitch, std::uint8_t vel, std::uint8_t ch) noexcept {
            if (written >= outEvents.size()) return;

            if (beat < blockStartBeat || beat >= blockEndBeat) return;


            const std::size_t eventFrame = transport.beatsToFrames(beat, sampleRate);
            const std::size_t offset = (eventFrame > blockStartFrame) ? (eventFrame - blockStartFrame) : 0;
            const std::size_t clampedOffset = std::min(offset, blockFrames - 1);

            outEvents[written++] = MidiEvent{
                .type = type,
                .channel = ch,
                .data1 = pitch,
                .data2 = vel,
                .sampleOffset = clampedOffset
            };
        };

        for (const MidiNote& note : notes) {
            if (note.durationBeats <= 0.0) continue;

            const double noteEndLocal = note.startBeat + note.durationBeats;
            if (noteEndLocal <= clipOffset) continue;

            const double effectiveLocalStart = std::max(note.startBeat, clipOffset);
            const double noteOnBeat = clipStart + (effectiveLocalStart - clipOffset);
            const double noteOffBeat = clipStart + (noteEndLocal - clipOffset);

            const std::uint8_t safeVel = (note.velocity == 0)
            ? 1u
            : static_cast<std::uint8_t>(std::min<std::uint8_t>(note.velocity, 127u));
            const std::uint8_t safePitch = static_cast<std::uint8_t>(note.pitch & 0x7Fu);
            const std::uint8_t safeCh = static_cast<std::uint8_t>(note.channel & 0x0Fu);

            emitAtBeat(noteOnBeat, MidiEventType::NoteOn, safePitch, safeVel, safeCh);
            emitAtBeat(noteOffBeat, MidiEventType::NoteOff, safePitch, 0u, safeCh);
        }

        return written;
    }
};

// Double-buffered UI-to-audio handoff; publish() happens on the UI thread,
// read() happens on the audio thread without locking or heap allocation.
class MidiClipBridge {
public:
    MidiClipBridge() = default;

    explicit MidiClipBridge(const MidiClip& initial) {
        MidiClipSnapshot snap{
            .notes = initial.notes(),
            .clipStartBeat = initial.clipStartBeat(),
            .clipOffsetBeats = initial.clipOffsetBeats()
        };
        buffers_[0] = snap;
        buffers_[1] = std::move(snap);
    }

    void publish(const MidiClip& clip) {
        const std::size_t writeIdx = 1u - activeIndex_.load(std::memory_order_acquire);
        buffers_[writeIdx].notes = clip.notes();
        buffers_[writeIdx].clipStartBeat = clip.clipStartBeat();
        buffers_[writeIdx].clipOffsetBeats = clip.clipOffsetBeats();
        activeIndex_.store(writeIdx, std::memory_order_release);
    }

    [[nodiscard]] const MidiClipSnapshot& read() const noexcept {
        const std::size_t readIdx = activeIndex_.load(std::memory_order_acquire);
        return buffers_[readIdx];
    }

private:
    std::array<MidiClipSnapshot, 2> buffers_{};
    std::atomic<std::size_t> activeIndex_{0};
};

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
    bool selected{false};          // piano roll selection; playback ignores it
};

// The notes themselves. A pattern has no position: where and how much of it plays is up to
// the clip instances that point at it (several instances can share one pattern).
// Note beats are relative to the start of the pattern.
class MidiPattern {
public:
    void addNote(MidiNote note) {
        notes_.push_back(note);
    }

    void clearNotes() noexcept {
        notes_.clear();
    }

    [[nodiscard]] const std::vector<MidiNote>& notes() const noexcept { return notes_; }

    // Editing access for the piano roll. UI thread only. The audio thread plays a snapshot
    // (MidiPatternBridge), so call publish() after editing for the change to be heard.
    [[nodiscard]] std::vector<MidiNote>& notesMutable() noexcept { return notes_; }

    void removeNote(std::size_t index) noexcept {
        if (index < notes_.size()) {
            notes_.erase(notes_.begin() + static_cast<std::ptrdiff_t>(index));
        }
    }

private:
    std::vector<MidiNote> notes_;
};

// One placement of a pattern on the timeline. It plays pattern beats
// [offsetBeats, offsetBeats + lengthBeats) starting at timeline beat startBeat. Notes that run
// past the end are cut off at the end. Like AudioClip, an instance lives in its track's list, so
// it does not store a track.
struct MidiClipInstance {
    std::uint32_t patternId{0};   // which pattern; 0 until patterns are kept in a list
    double startBeat{0.0};        // timeline beat where the clip begins
    double lengthBeats{4.0};      // how long the clip is on the timeline
    double offsetBeats{0.0};      // pattern beat that plays at startBeat (trimming the clip's start)

    [[nodiscard]] double endBeat() const noexcept { return startBeat + lengthBeats; }
};

struct ScheduledMidiEvent {
    MidiEvent event{};
    double timelineBeat{0.0};
};

struct MidiPatternSnapshot {
    std::vector<MidiNote> notes;
};

inline constexpr std::size_t kMaxSnapshotNotes = 4096;

class MidiClipScheduler {
public:
    [[nodiscard]] static std::size_t collectBlockEvents(
        const MidiPattern& pattern,
        const MidiClipInstance& instance,
        const Transport& transport,
        std::size_t blockStartFrame,
        std::size_t blockFrames,
        double sampleRate,
        std::span<MidiEvent> outEvents
    ) noexcept {
        return collectFromNotes(
            pattern.notes(),
            instance,
            transport,
            blockStartFrame,
            blockFrames,
            sampleRate,
            outEvents
        );
    }

    [[nodiscard]] static std::size_t collectBlockEventsFromSnapshot(
        const MidiPatternSnapshot& pattern,
        const MidiClipInstance& instance,
        const Transport& transport,
        std::size_t blockStartFrame,
        std::size_t blockFrames,
        double sampleRate,
        std::span<MidiEvent> outEvents
    ) noexcept {
        return collectFromNotes(
            pattern.notes,
            instance,
            transport,
            blockStartFrame,
            blockFrames,
            sampleRate,
            outEvents
        );
    }

    // Puts events in playing order. Use it after merging events from several clips.
    static void sort(std::span<MidiEvent> ev) noexcept { sortEvents(ev); }

private:
    [[nodiscard]] static std::size_t collectFromNotes(
        std::span<const MidiNote> notes,
        const MidiClipInstance& instance,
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

            if (beat + 1e-9 < blockStartBeat || beat + 1e-9 >= blockEndBeat) return;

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

        const double clipStart = instance.startBeat;
        const double clipOffset = instance.offsetBeats;
        const double clipEndLocal = clipOffset + instance.lengthBeats;   // pattern beat where the clip ends
        if (instance.lengthBeats <= 0.0) return 0;

        for (const MidiNote& note : notes) {
            if (note.durationBeats <= 0.0) continue;

            const double noteEndLocal = note.startBeat + note.durationBeats;
            if (noteEndLocal <= clipOffset) continue;        // ended before the clip starts
            if (note.startBeat >= clipEndLocal) continue;    // starts after the clip ends

            // A note that began before the offset starts at the clip start. One that runs past
            // the end of the clip is cut off there.
            const double effectiveLocalStart = std::max(note.startBeat, clipOffset);
            const double effectiveLocalEnd = std::min(noteEndLocal, clipEndLocal);
            const double noteOnBeat = clipStart + (effectiveLocalStart - clipOffset);
            const double noteOffBeat = clipStart + (effectiveLocalEnd - clipOffset);

            const std::uint8_t safeVel = (note.velocity == 0)
            ? 1u
            : static_cast<std::uint8_t>(std::min<std::uint8_t>(note.velocity, 127u));
            const std::uint8_t safePitch = static_cast<std::uint8_t>(note.pitch & 0x7Fu);
            const std::uint8_t safeCh = static_cast<std::uint8_t>(note.channel & 0x0Fu);

            emitAtBeat(noteOnBeat, MidiEventType::NoteOn, safePitch, safeVel, safeCh);
            emitAtBeat(noteOffBeat, MidiEventType::NoteOff, safePitch, 0u, safeCh);
        }

        sortEvents(outEvents.first(written));
        return written;
    }

    // The synth consumes events in order of sampleOffset, but notes can be stored in any order
    // (the piano roll appends new notes at the end). At the same sample NoteOff goes first, so a
    // note starting exactly where another note of the same pitch ends is not cut by that NoteOff.
    static void sortEvents(std::span<MidiEvent> ev) noexcept {
        auto before = [](const MidiEvent& a, const MidiEvent& b) noexcept {
            if (a.sampleOffset != b.sampleOffset) return a.sampleOffset < b.sampleOffset;
            return a.type == MidiEventType::NoteOff && b.type != MidiEventType::NoteOff;
        };
        for (std::size_t i = 1; i < ev.size(); ++i) {   // insertion sort: no allocation
            const MidiEvent e = ev[i];
            std::size_t j = i;
            while (j > 0 && before(e, ev[j - 1])) { ev[j] = ev[j - 1]; --j; }
            ev[j] = e;
        }
    }
};

// Lock-free triple buffer: publish() on the UI thread, read() on the audio thread. No locks, no allocation.
class MidiPatternBridge {
public:
    MidiPatternBridge() { init(); }

    explicit MidiPatternBridge(const MidiPattern& initial) {
        init();
        for (auto& b : buffers_) fill(b, initial);
    }

    void publish(const MidiPattern& pattern) {
        fill(buffers_[back_], pattern);
        const unsigned old = middle_.exchange(back_ | kDirty, std::memory_order_acq_rel);
        back_ = old & kIndexMask;
    }

    // Audio thread only.
    [[nodiscard]] const MidiPatternSnapshot& read() noexcept {
        if ((middle_.load(std::memory_order_relaxed) & kDirty) != 0) {
            const unsigned old = middle_.exchange(front_, std::memory_order_acq_rel);
            front_ = old & kIndexMask;
        }
        return buffers_[front_];
    }

private:
    static constexpr unsigned kDirty = 4u;
    static constexpr unsigned kIndexMask = 3u;

    void init() { for (auto& b : buffers_) b.notes.reserve(kMaxSnapshotNotes); }

    static void fill(MidiPatternSnapshot& dst, const MidiPattern& src) {
        const auto& n = src.notes();
        const std::size_t count = std::min(n.size(), kMaxSnapshotNotes);
        dst.notes.assign(n.begin(), n.begin() + static_cast<std::ptrdiff_t>(count)); // no allocation
    }

    std::array<MidiPatternSnapshot, 3> buffers_{};
    unsigned back_{0};                 // UI thread's private slot
    unsigned front_{1};                // audio thread's private slot
    std::atomic<unsigned> middle_{2};  // slot in transit (+ kDirty when new)
};

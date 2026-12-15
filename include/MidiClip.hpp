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

    // Editing access for the piano roll. UI thread only. The audio thread plays a snapshot
    // (MidiClipBridge), so call publish() after editing for the change to be heard.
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

inline constexpr std::size_t kMaxSnapshotNotes = 4096;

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
class MidiClipBridge {
public:
    MidiClipBridge() { init(); }

    explicit MidiClipBridge(const MidiClip& initial) {
        init();
        for (auto& b : buffers_) fill(b, initial);
    }

    void publish(const MidiClip& clip) {
        fill(buffers_[back_], clip);
        const unsigned old = middle_.exchange(back_ | kDirty, std::memory_order_acq_rel);
        back_ = old & kIndexMask;
    }

    // Audio thread only.
    [[nodiscard]] const MidiClipSnapshot& read() noexcept {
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

    static void fill(MidiClipSnapshot& dst, const MidiClip& src) {
        const auto& n = src.notes();
        const std::size_t count = std::min(n.size(), kMaxSnapshotNotes);
        dst.notes.assign(n.begin(), n.begin() + static_cast<std::ptrdiff_t>(count)); // no allocation
        dst.clipStartBeat = src.clipStartBeat();
        dst.clipOffsetBeats = src.clipOffsetBeats();
    }

    std::array<MidiClipSnapshot, 3> buffers_{};
    unsigned back_{0};                 // UI thread's private slot
    unsigned front_{1};                // audio thread's private slot
    std::atomic<unsigned> middle_{2};  // slot in transit (+ kDirty when new)
};

#pragma once

// MIDI notes, clip placements and block scheduling, in quarter-note beats. The UI edits MidiPattern;
// the audio thread reads MidiPatternSnapshot through MidiPatternBridge.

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
#include <limits>
#include <cmath>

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
inline constexpr int kMaxTranspose = 48;

struct MidiClipInstance {
    std::uint32_t patternId{0};   // the pattern's id in MidiPatternStore
    double startBeat{0.0};        // timeline beat where the clip begins
    double lengthBeats{4.0};      // how long the clip is on the timeline
    double offsetBeats{0.0};      // pattern beat that plays at startBeat (trimming the clip's start)
    int transpose{0};             // semitones added to every note when this clip plays (-kMaxTranspose..kMaxTranspose)

    [[nodiscard]] double endBeat() const noexcept { return startBeat + lengthBeats; }
};

// Fills a fixed buffer with one block's events. When the buffer is full a NoteOff is never
// thrown away in favour of a NoteOn: it takes the place of a NoteOn already in the buffer, so
// at worst a note is missed rather than left sounding forever. Only when the buffer holds
// nothing but NoteOffs is one really lost; lostNoteOff() then tells the host to silence the synth.
class MidiEventSink {
public:
    explicit MidiEventSink(std::span<MidiEvent> out) noexcept : out_(out) {}

    void push(const MidiEvent& event) noexcept {
        if (count_ < out_.size()) {
            out_[count_++] = event;
            return;
        }
        overflowed_ = true;
        if (event.type != MidiEventType::NoteOff) return;   // a lost NoteOn only means a missed note

        for (std::size_t i = count_; i-- > 0;) {
            if (out_[i].type == MidiEventType::NoteOn) {
                out_[i] = event;
                return;
            }
        }
        lostNoteOff_ = true;
    }

    [[nodiscard]] std::size_t size() const noexcept { return count_; }
    [[nodiscard]] bool overflowed() const noexcept { return overflowed_; }
    [[nodiscard]] bool lostNoteOff() const noexcept { return lostNoteOff_; }
    [[nodiscard]] std::span<MidiEvent> events() noexcept { return out_.first(count_); }

private:
    std::span<MidiEvent> out_;
    std::size_t count_{0};
    bool overflowed_{false};
    bool lostNoteOff_{false};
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
    // Both return the events sorted, and how many there are. If `outEvents` is too small, notes
    // are missed but a NoteOff is kept in preference to a NoteOn (see MidiEventSink).
    [[nodiscard]] static std::size_t collectBlockEvents(
        const MidiPattern& pattern,
        const MidiClipInstance& instance,
        const Transport& transport,
        std::size_t blockStartFrame,
        std::size_t blockFrames,
        double sampleRate,
        std::span<MidiEvent> outEvents
    ) noexcept {
        MidiEventSink sink(outEvents);
        collectFromNotes(pattern.notes(), instance, transport, blockStartFrame, blockFrames, sampleRate, sink, false);
        sortEvents(sink.events());
        return sink.size();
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
        MidiEventSink sink(outEvents);
        collectFromNotes(pattern.notes, instance, transport, blockStartFrame, blockFrames, sampleRate, sink, false);
        sortEvents(sink.events());
        return sink.size();
    }

    static void collectBlockEventsInto(
        const MidiPatternSnapshot& pattern,
        const MidiClipInstance& instance,
        const Transport& transport,
        std::size_t blockStartFrame,
        std::size_t blockFrames,
        double sampleRate,
        MidiEventSink& sink,
        bool jump
    ) noexcept {
        collectFromNotes(pattern.notes, instance, transport,
                        blockStartFrame, blockFrames, sampleRate, sink, jump);
    }

    // Puts events in playing order. Use it after merging events from several clips.
    static void sort(std::span<MidiEvent> ev) noexcept { sortEvents(ev); }

private:
    static void collectFromNotes(
        std::span<const MidiNote> notes,
        const MidiClipInstance& instance,
        const Transport& transport,
        std::size_t blockStartFrame,
        std::size_t blockFrames,
        double sampleRate,
        MidiEventSink& sink,
        bool jump
    ) noexcept {
        if (!transport.isPlaying() || blockFrames == 0 || sampleRate <= 0.0) return;

        const double spb = transport.samplesPerBeat(sampleRate);
        if (!(spb > 0.0) || !transport.isPlaying() || blockFrames == 0) return;

        const std::size_t blockEndFrame = blockStartFrame + blockFrames;

        auto toFrame = [&](double beat) noexcept -> std::size_t {
            if (!(beat > 0.0)) return 0;
            const double exact = beat * spb;
            const double maxFrames = static_cast<double>(std::numeric_limits<std::size_t>::max());
            if (exact >= maxFrames) return std::numeric_limits<std::size_t>::max();
            return static_cast<std::size_t>(std::llround(exact));
        };

        auto emitAtFrame = [&](std::size_t eventFrame, MidiEventType type,
                            std::uint8_t pitch, std::uint8_t vel, std::uint8_t ch) noexcept {
            // blockEndFrame belongs to the next block, so it cannot be emitted twice.
            if (eventFrame < blockStartFrame || eventFrame >= blockEndFrame) return;
            sink.push(MidiEvent{
                .type = type,
                .channel = ch,
                .data1 = pitch,
                .data2 = vel,
                .sampleOffset = eventFrame - blockStartFrame
            });
        };

        const double clipStart = instance.startBeat;
        const double clipOffset = instance.offsetBeats;
        const double clipEndLocal = clipOffset + instance.lengthBeats;   // pattern beat where the clip ends
        if (instance.lengthBeats <= 0.0) return;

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
            // A note moved out of 0..127 by the clip's transpose is left out, not folded back in.
            const int shifted = static_cast<int>(note.pitch & 0x7Fu) + std::clamp(instance.transpose, -kMaxTranspose, kMaxTranspose);
            if (shifted < 0 || shifted > 127) continue;
            const std::uint8_t safePitch = static_cast<std::uint8_t>(shifted);
            const std::uint8_t safeCh = static_cast<std::uint8_t>(note.channel & 0x0Fu);

            const std::size_t onFrame  = toFrame(noteOnBeat);
            const std::size_t offFrame = std::max(toFrame(noteOffBeat), onFrame + 1); // at least one sample

            if (jump && onFrame < blockStartFrame && offFrame > blockStartFrame)
                emitAtFrame(blockStartFrame, MidiEventType::NoteOn, safePitch, safeVel, safeCh);

            emitAtFrame(onFrame, MidiEventType::NoteOn, safePitch, safeVel, safeCh);
            emitAtFrame(offFrame, MidiEventType::NoteOff, safePitch, 0u, safeCh);
        }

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

// Lock-free triple buffer: publish() on the UI thread, read() on the audio thread. No locks, and
// the audio thread never allocates. publish() may allocate: it writes only the UI thread's own
// buffer, so each buffer grows to the pattern's real note count (an empty pattern costs nothing)
// and the audio thread never sees a buffer while it is being resized.
class MidiPatternBridge {
public:
    MidiPatternBridge() = default;

    explicit MidiPatternBridge(const MidiPattern& initial) {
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

    // The piano roll already stops at kMaxSnapshotNotes; this is only a safety net.
    static void fill(MidiPatternSnapshot& dst, const MidiPattern& src) {
        const auto& n = src.notes();
        const std::size_t count = std::min(n.size(), kMaxSnapshotNotes);
        dst.notes.assign(n.begin(), n.begin() + static_cast<std::ptrdiff_t>(count));
    }

    std::array<MidiPatternSnapshot, 3> buffers_{};
    unsigned back_{0};                 // UI thread's private slot
    unsigned front_{1};                // audio thread's private slot
    std::atomic<unsigned> middle_{2};  // slot in transit (+ kDirty when new)
};

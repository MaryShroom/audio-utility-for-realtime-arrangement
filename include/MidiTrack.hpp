#pragma once

#include "MidiClip.hpp"
#include "PolySynth.hpp"
#include "SynthSettings.hpp"
#include "Transport.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

inline constexpr std::size_t kMaxPatterns = 256;
inline constexpr std::uint32_t kNoPattern = 0xFFFFFFFFu;

// Every MIDI pattern in the project. Clip instances point at a pattern by id (its index here).
// A slot is never moved or freed once added, so the audio thread can read it at any time.
//
// UI thread: add, pattern, name, publish.   Audio thread: readForAudio.
class MidiPatternStore {
public:
    // Returns the new pattern's id, or kNoPattern when the store is full.
    [[nodiscard]] std::uint32_t add(std::string name = "Pattern");

    // A new pattern ("Pattern N") holding a copy of `source`'s notes, already published.
    // Returns kNoPattern when the store is full or `source` is not a pattern.
    [[nodiscard]] std::uint32_t clone(std::uint32_t source);

    // For a copied track: points each clip at its own copy of its pattern. Clips that shared a
    // pattern in the original still share one, the copy's. If the store is full, those clips
    // keep the original pattern.
    void giveOwnPatterns(std::vector<MidiClipInstance>& clips);

    [[nodiscard]] std::size_t count() const noexcept { return count_.load(std::memory_order_acquire); }
    [[nodiscard]] bool valid(std::uint32_t id) const noexcept { return id < count(); }

    // Editable notes (piano roll). Call publish(id) after changing them to be heard.
    [[nodiscard]] MidiPattern& pattern(std::uint32_t id) { return slots_[id]->pattern; }
    [[nodiscard]] const MidiPattern& pattern(std::uint32_t id) const { return slots_[id]->pattern; }

    // Deleted from the CLIPS list (UI thread only; undoable). The slot and its id stay, so clips and
    // the audio thread never point at freed memory. Only a pattern no clip uses may be removed.
    [[nodiscard]] bool isRemoved(std::uint32_t id) const noexcept { return valid(id) && slots_[id]->removed; }
    void setRemoved(std::uint32_t id, bool removed) noexcept { if (valid(id)) slots_[id]->removed = removed; }

    [[nodiscard]] const std::string& name(std::uint32_t id) const { return slots_[id]->name; }
    void setName(std::uint32_t id, std::string name) { slots_[id]->name = std::move(name); }

    void publish(std::uint32_t id) {
        if (valid(id)) slots_[id]->bridge.publish(slots_[id]->pattern);
    }

    // Latest published notes, or nullptr for a bad id. One audio thread only.
    [[nodiscard]] const MidiPatternSnapshot* readForAudio(std::uint32_t id) noexcept {
        return valid(id) ? &slots_[id]->bridge.read() : nullptr;
    }

private:
    struct Slot {
        explicit Slot(std::string n) : name(std::move(n)) {}
        std::string name;
        bool removed{false};       // UI thread
        MidiPattern pattern;       // UI thread
        MidiPatternBridge bridge;  // hands copies of `pattern` to the audio thread
    };

    std::array<std::unique_ptr<Slot>, kMaxPatterns> slots_{};
    std::atomic<std::size_t> count_{0};
};

// The MIDI clips placed on one track. The list is replaced as a whole and published atomically,
// exactly like AudioTrack's clip list, so it can be edited while playing.
class MidiTrack {
public:
    // `sampleRate` is the rate the track's synth runs at.
    explicit MidiTrack(double sampleRate = 48000.0);
    ~MidiTrack();
    MidiTrack(const MidiTrack&) = delete;
    MidiTrack& operator=(const MidiTrack&) = delete;

    // Control (UI) thread only, one writer at a time.
    void addInstance(MidiClipInstance instance);
    void setInstances(std::vector<MidiClipInstance> instances);
    void clearInstances();

    // Control (UI) thread only: valid until the next addInstance / setInstances / clearInstances.
    [[nodiscard]] const std::vector<MidiClipInstance>& instances() const noexcept {
        return live_.load(std::memory_order_acquire)->instances;
    }

    // Goes up on every change to the list. The audio side uses it to notice edits.
    [[nodiscard]] std::uint32_t revision() const noexcept {
        return revision_.load(std::memory_order_acquire);
    }

    // Audio thread. Adds this track's NoteOn / NoteOff events for the block to `sink`, NOT sorted
    // across instances: the caller sorts the sink's events once at the end. Every instance is
    // visited even when the sink is full, so NoteOffs still get through (see MidiEventSink).
    // Performs zero heap allocations and zero locks. One audio thread at a time.
    void collectEvents(
        MidiPatternStore& patterns,
        const Transport& transport,
        std::size_t blockStartFrame,
        std::size_t blockFrames,
        double sampleRate,
        MidiEventSink& sink,
        bool jump
    ) const noexcept;

    // Not while the audio thread is running (setup, or after the engine is stopped).
    void prepare(double sampleRate) noexcept;

    // Audio thread. This track's own synth: plays the block's clips into `outMono` (overwritten,
    // `numFrames` long). Call it for every block that is played, also when the track is not
    // `audible` (muted, or another track is soloed): then it renders silence and cuts the voices
    // once. Notes are also released when the clip list changes, when the playhead jumps and
    // when a NoteOff could not be kept. No heap allocations, no locks.
    void renderBlock(
        MidiPatternStore& patterns,
        const Transport& transport,
        std::size_t blockStartFrame,
        std::size_t numFrames,
        bool audible,
        std::span<float> outMono
    ) noexcept;

    // Audio thread. Cuts every voice (the transport stopped).
    void silence() noexcept;

    // Live notes (the computer keyboard): the control (UI) thread calls these, one thread only; the audio thread plays
    // them at the start of its next block, while the song plays (renderBlock) or stopped (renderLive). Lock-free.
    // Pitch 0..127, velocity 1..127. If the queue is ever full the track cuts its voices instead of hanging a note.
    void liveNoteOn(std::uint8_t pitch, std::uint8_t velocity) noexcept;
    void liveNoteOff(std::uint8_t pitch) noexcept;
    void liveAllNotesOff() noexcept;
    // The pedal and the wheels. Each is a plain value that the hand (UI thread, these calls), an automation lane
    // (Mixer::applyAutomation) or the stop of the song sets; the synth reads them at the start of every block.
    void liveSustain(bool down) noexcept { control(MidiControl::Sustain).store(down ? 1.0f : 0.0f, std::memory_order_release); }
    void livePitchBend(int value14) noexcept {   // 0..16383, 8192 = centre
        control(MidiControl::PitchBend).store(std::clamp(static_cast<float>(value14 - 8192) / 8192.0f, -1.0f, 1.0f), std::memory_order_release);
    }
    void liveModWheel(std::uint8_t value) noexcept {   // 0..127
        control(MidiControl::ModWheel).store(static_cast<float>(value & 0x7Fu) / 127.0f, std::memory_order_release);
    }
    enum class MidiControl : std::uint8_t { Sustain, PitchBend, ModWheel };
    [[nodiscard]] std::atomic<float>& control(MidiControl c) noexcept { return controls_[static_cast<std::size_t>(c)]; }

    // Audio thread, transport stopped: plays only the live notes into `outMono` (overwritten, `numFrames` long).
    void renderLive(std::size_t numFrames, bool audible, std::span<float> outMono) noexcept;

    // Audio thread: live notes are waiting, or the synth is still sounding (a note's release): the stopped
    // transport has to keep rendering this track.
    [[nodiscard]] bool liveBusy() const noexcept;

    // This track's synth sound (waveform and ADSR). Control (UI) thread: set it any time, also while playing;
    // the audio thread picks it up at the start of its next block.
    void setSynthSettings(const SynthSettings& s) noexcept;
    [[nodiscard]] SynthSettings synthSettings() const noexcept;

    // The synth itself, for set-up. Not while rendering.
    [[nodiscard]] PolySynth<16>& synth() noexcept { return synth_; }

private:
    struct InstanceList {
        std::vector<MidiClipInstance> instances;
    };

    void publish(std::vector<MidiClipInstance> instances);
    void reclaimRetired();

    std::atomic<const InstanceList*> live_;
    mutable std::atomic<const InstanceList*> hazard_{nullptr};   // the list the audio thread is reading
    std::vector<std::unique_ptr<const InstanceList>> retired_;   // replaced lists, freed once unused
    std::atomic<std::uint32_t> revision_{1};

    // Audio thread only
    static constexpr std::size_t kMaxBlockEvents = 2048;
    PolySynth<16> synth_;
    SynthSettings appliedSynth_;             // what synth_ has now (it starts as PolySynth's defaults)
    // The wanted settings: one atomic per field, so the UI thread can change them while the audio thread reads
    // (a block may hear a slider move half way; each value is always whole).
    std::atomic<std::uint8_t> wantWave_{static_cast<std::uint8_t>(SynthWaveform::Sawtooth)};
    std::atomic<float> wantAttack_{0.01f};
    std::atomic<float> wantDecay_{0.1f};
    std::atomic<float> wantSustain_{0.7f};
    std::atomic<float> wantRelease_{0.2f};
    std::vector<MidiEvent> events_;          // this block's events, allocated once in the constructor
    double sampleRate_{48000.0};
    std::uint32_t lastRevision_{0};
    std::size_t expectedNextFrame_{static_cast<std::size_t>(-1)};
    double lastBpm_{0.0};
    // Live notes: UI thread pushes, audio thread pops (single producer, single consumer).
    static constexpr std::uint32_t kLiveCap = 64;   // a power of two
    bool pushLive(std::uint32_t packed) noexcept;
    void applyLive(bool play) noexcept;
    void applySynthWanted() noexcept;
    std::array<std::uint32_t, kLiveCap> liveBuf_{};
    std::atomic<std::uint32_t> liveHead_{0};
    std::atomic<std::uint32_t> liveTail_{0};
    std::array<std::atomic<float>, 3> controls_{};   // MidiControl: 0 / 1, -1..1, 0..1 (all 0 = pedal up, wheels centred)
    void applyControls() noexcept;
    bool wasPlaying_{false};                     // the last block was the song: the first stopped block puts the pedal and wheels back
    std::atomic<bool> liveLost_{false};          // a push did not fit: cut the voices
    std::atomic<bool> sounding_{false};          // audio thread: a voice is active
    bool lastAudible_{false};
    bool silenceNext_{false};                // a NoteOff was lost last block
};

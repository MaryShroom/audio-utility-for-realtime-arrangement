#pragma once

#include "MidiClip.hpp"
#include "Transport.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

inline constexpr std::size_t kMaxPatterns = 128;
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
    MidiTrack();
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
        MidiEventSink& sink
    ) const noexcept;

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
};

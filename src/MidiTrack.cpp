#include "MidiTrack.hpp"

#include <algorithm>
#include <utility>

std::uint32_t MidiPatternStore::add(std::string name) {
    const std::size_t index = count_.load(std::memory_order_relaxed);   // single writer
    if (index >= kMaxPatterns) return kNoPattern;

    slots_[index] = std::make_unique<Slot>(std::move(name));            // build it completely first
    count_.store(index + 1, std::memory_order_release);                  // then publish
    return static_cast<std::uint32_t>(index);
}

MidiTrack::MidiTrack() : live_(new InstanceList{}) {}

MidiTrack::~MidiTrack() {
    delete live_.load(std::memory_order_acquire);
}

void MidiTrack::addInstance(MidiClipInstance instance) {
    std::vector<MidiClipInstance> next = instances();
    next.push_back(instance);
    publish(std::move(next));
}

void MidiTrack::setInstances(std::vector<MidiClipInstance> instances) {
    publish(std::move(instances));
}

void MidiTrack::clearInstances() {
    publish({});
}

void MidiTrack::publish(std::vector<MidiClipInstance> instances) {
    const InstanceList* next = new InstanceList{std::move(instances)};
    const InstanceList* old = live_.exchange(next, std::memory_order_seq_cst);
    revision_.fetch_add(1, std::memory_order_release);
    retired_.emplace_back(old);
    reclaimRetired();
}

// Frees every replaced list the audio thread is not reading.
void MidiTrack::reclaimRetired() {
    const InstanceList* inUse = hazard_.load(std::memory_order_seq_cst);
    std::erase_if(retired_, [inUse](const std::unique_ptr<const InstanceList>& l) { return l.get() != inUse; });
}

std::size_t MidiTrack::collectEvents(
    MidiPatternStore& patterns,
    const Transport& transport,
    std::size_t blockStartFrame,
    std::size_t blockFrames,
    double sampleRate,
    std::span<MidiEvent> out
) const noexcept {
    if (blockFrames == 0 || out.empty()) return 0;

    // Announce which list is being read (hazard pointer), so the control thread cannot free it.
    const InstanceList* list = nullptr;
    do {
        list = live_.load(std::memory_order_seq_cst);
        hazard_.store(list, std::memory_order_seq_cst);
    } while (list != live_.load(std::memory_order_seq_cst));

    struct Release {
        std::atomic<const InstanceList*>& h;
        ~Release() { h.store(nullptr, std::memory_order_release); }
    } release{hazard_};

    std::size_t written = 0;
    for (const MidiClipInstance& instance : list->instances) {
        if (written >= out.size()) break;
        const MidiPatternSnapshot* notes = patterns.readForAudio(instance.patternId);
        if (notes == nullptr) continue;

        written += MidiClipScheduler::collectBlockEventsFromSnapshot(
            *notes, instance, transport, blockStartFrame, blockFrames, sampleRate,
            out.subspan(written));
    }
    return written;
}

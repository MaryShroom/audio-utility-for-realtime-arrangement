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

std::uint32_t MidiPatternStore::clone(std::uint32_t source) {
    if (!valid(source)) return kNoPattern;
    const std::uint32_t id = add("Pattern " + std::to_string(count() + 1));
    if (id == kNoPattern) return kNoPattern;
    std::vector<MidiNote> notes = slots_[source]->pattern.notes();
    for (MidiNote& n : notes) n.selected = false;
    slots_[id]->pattern.notesMutable() = std::move(notes);
    publish(id);
    return id;
}

void MidiPatternStore::giveOwnPatterns(std::vector<MidiClipInstance>& clips) {
    std::vector<std::pair<std::uint32_t, std::uint32_t>> made;   // old id, new id
    for (MidiClipInstance& clip : clips) {
        const auto it = std::find_if(made.begin(), made.end(),
                                     [&](const auto& m) { return m.first == clip.patternId; });
        if (it != made.end()) {
            clip.patternId = it->second;
            continue;
        }
        const std::uint32_t own = clone(clip.patternId);
        const std::uint32_t old = clip.patternId;
        if (own != kNoPattern) clip.patternId = own;
        made.emplace_back(old, clip.patternId);
    }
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

void MidiTrack::collectEvents(
    MidiPatternStore& patterns,
    const Transport& transport,
    std::size_t blockStartFrame,
    std::size_t blockFrames,
    double sampleRate,
    MidiEventSink& sink
) const noexcept {
    if (blockFrames == 0) return;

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

    for (const MidiClipInstance& instance : list->instances) {
        const MidiPatternSnapshot* notes = patterns.readForAudio(instance.patternId);
        if (notes == nullptr) continue;

        MidiClipScheduler::collectBlockEventsInto(
            *notes, instance, transport, blockStartFrame, blockFrames, sampleRate, sink);
    }
}

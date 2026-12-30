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

MidiTrack::MidiTrack(double sampleRate) : live_(new InstanceList{}), events_(kMaxBlockEvents) {
    prepare(sampleRate);
    synth_.setWaveform(SynthWaveform::Triangle);
    synth_.setAdsr(0.005f, 0.08f, 0.65f, 0.12f);
    synth_.setMasterGain(0.5f);   // the track's centre pan takes 3 dB off: this keeps the old level
}

void MidiTrack::prepare(double sampleRate) noexcept {
    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 48000.0;
    synth_.prepare(sampleRate_);
}

void MidiTrack::silence() noexcept {
    synth_.reset();
    expectedNextFrame_ = static_cast<std::size_t>(-1);
    lastBpm_ = 0.0;
    lastAudible_ = false;
    silenceNext_ = false;
}

void MidiTrack::renderBlock(
    MidiPatternStore& patterns,
    const Transport& transport,
    std::size_t blockStartFrame,
    std::size_t numFrames,
    bool audible,
    std::span<float> outMono
) noexcept {
    const std::size_t n = std::min(numFrames, outMono.size());
    std::fill_n(outMono.begin(), n, 0.0f);

    // A change of waveform or envelope made by the UI since the last block.
    {
        SynthSettings want;
        want.wave = static_cast<SynthWaveform>(wantWave_.load(std::memory_order_relaxed));
        want.attack = wantAttack_.load(std::memory_order_relaxed);
        want.decay = wantDecay_.load(std::memory_order_relaxed);
        want.sustain = wantSustain_.load(std::memory_order_relaxed);
        want.release = wantRelease_.load(std::memory_order_relaxed);
        if (want != appliedSynth_) {
            synth_.setWaveform(want.wave);
            synth_.setAdsr(want.attack, want.decay, want.sustain, want.release);
            appliedSynth_ = want;
        }
    }

    const double bpm = transport.bpm();
    const bool tempoChanged = bpm != lastBpm_;
    const bool jumped = blockStartFrame != expectedNextFrame_ || tempoChanged;
    expectedNextFrame_ = blockStartFrame + n;   // was numFrames; do not skip a short span
    lastBpm_ = bpm;

    if (!audible) {
        if (lastAudible_) synth_.reset();
        lastAudible_ = false;
        silenceNext_ = false;
        return;
    }

    const std::uint32_t rev = revision();
    if (jumped || rev != lastRevision_ || silenceNext_) synth_.allNotesOff();   // notes may miss their NoteOff
    lastRevision_ = rev;
    lastAudible_ = true;

    MidiEventSink sink{std::span<MidiEvent>(events_.data(), events_.size())};
    collectEvents(patterns, transport, blockStartFrame, n, sampleRate_, sink, jumped);
    MidiClipScheduler::sort(sink.events());   // instances were collected one by one
    silenceNext_ = sink.lostNoteOff();        // takes effect at the start of the next block

    synth_.renderBlock(outMono.first(n), n, sink.events());
}

void MidiTrack::setSynthSettings(const SynthSettings& in) noexcept {
    const SynthSettings s = in.sanitized();
    wantWave_.store(static_cast<std::uint8_t>(s.wave), std::memory_order_relaxed);
    wantAttack_.store(s.attack, std::memory_order_relaxed);
    wantDecay_.store(s.decay, std::memory_order_relaxed);
    wantSustain_.store(s.sustain, std::memory_order_relaxed);
    wantRelease_.store(s.release, std::memory_order_relaxed);
}

SynthSettings MidiTrack::synthSettings() const noexcept {
    SynthSettings s;
    s.wave = static_cast<SynthWaveform>(wantWave_.load(std::memory_order_relaxed));
    s.attack = wantAttack_.load(std::memory_order_relaxed);
    s.decay = wantDecay_.load(std::memory_order_relaxed);
    s.sustain = wantSustain_.load(std::memory_order_relaxed);
    s.release = wantRelease_.load(std::memory_order_relaxed);
    return s;
}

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
    MidiEventSink& sink,
    bool jump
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
            *notes, instance, transport, blockStartFrame, blockFrames, sampleRate, sink, jump);
    }
}

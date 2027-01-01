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
    sounding_.store(false, std::memory_order_relaxed);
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

    applySynthWanted();

    const double bpm = transport.bpm();
    const bool tempoChanged = bpm != lastBpm_;
    const bool jumped = blockStartFrame != expectedNextFrame_ || tempoChanged;
    expectedNextFrame_ = blockStartFrame + n;   // was numFrames; do not skip a short span
    lastBpm_ = bpm;

    if (!audible) {
        if (lastAudible_) synth_.reset();
        lastAudible_ = false;
        silenceNext_ = false;
        applyLive(false);   // (nobody hears live notes of a muted track)
        sounding_.store(false, std::memory_order_relaxed);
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

    applyLive(true);   // after the cut above: a live note is not lost to it
    synth_.renderBlock(outMono.first(n), n, sink.events());
    sounding_.store(synth_.anyActive(), std::memory_order_relaxed);
}

// A change of waveform or envelope made by the UI since the last block.
void MidiTrack::applySynthWanted() noexcept {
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

// Live event: bits 0..7 kind (1 on, 2 off, 3 all off), 8..15 pitch, 16..23 velocity.
bool MidiTrack::pushLive(std::uint32_t packed) noexcept {
    const std::uint32_t head = liveHead_.load(std::memory_order_relaxed);
    const std::uint32_t tail = liveTail_.load(std::memory_order_acquire);
    if (head - tail >= kLiveCap) {
        liveLost_.store(true, std::memory_order_release);
        return false;
    }
    liveBuf_[head % kLiveCap] = packed;
    liveHead_.store(head + 1, std::memory_order_release);
    return true;
}

void MidiTrack::liveNoteOn(std::uint8_t pitch, std::uint8_t velocity) noexcept {
    (void)pushLive(1u | (static_cast<std::uint32_t>(pitch & 0x7Fu) << 8) |
                   (static_cast<std::uint32_t>(std::clamp<int>(velocity, 1, 127)) << 16));
}

void MidiTrack::liveNoteOff(std::uint8_t pitch) noexcept {
    (void)pushLive(2u | (static_cast<std::uint32_t>(pitch & 0x7Fu) << 8));
}

void MidiTrack::liveAllNotesOff() noexcept {
    (void)pushLive(3u);
}

// (kinds 4..6: the pedal, the pitch wheel, the mod wheel. A lost one only means a stale wheel position until the next move;
// a lost pedal-up is the bad one, so the pedal also comes up when the queue overflows, see applyLive.)
void MidiTrack::liveSustain(bool down) noexcept {
    (void)pushLive(4u | (down ? (127u << 16) : 0u));
}

void MidiTrack::livePitchBend(int value14) noexcept {
    (void)pushLive(5u | (static_cast<std::uint32_t>(std::clamp(value14, 0, 16383)) << 8));
}

void MidiTrack::liveModWheel(std::uint8_t value) noexcept {
    (void)pushLive(6u | (static_cast<std::uint32_t>(value & 0x7Fu) << 16));
}

// Audio thread. `play` false: the events are thrown away.
void MidiTrack::applyLive(bool play) noexcept {
    if (liveLost_.exchange(false, std::memory_order_acq_rel)) { synth_.allNotesOff(); synth_.resetControllers(); }
    std::uint32_t tail = liveTail_.load(std::memory_order_relaxed);
    const std::uint32_t head = liveHead_.load(std::memory_order_acquire);
    while (tail != head) {
        const std::uint32_t e = liveBuf_[tail % kLiveCap];
        ++tail;
        if (!play) continue;
        const auto pitch = static_cast<std::uint8_t>((e >> 8) & 0x7Fu);
        switch (e & 0xFFu) {
            case 1: synth_.noteOn(0, pitch, static_cast<std::uint8_t>((e >> 16) & 0x7Fu)); break;
            case 2: synth_.noteOff(0, pitch); break;
            case 3: synth_.allNotesOff(); synth_.resetControllers(); break;
            case 4: synth_.setSustain(((e >> 16) & 0x7Fu) != 0u); break;
            case 5: synth_.setPitchBend14(static_cast<int>((e >> 8) & 0x3FFFu)); break;
            case 6: synth_.setModWheel(static_cast<float>((e >> 16) & 0x7Fu) / 127.0f); break;
            default: break;
        }
    }
    liveTail_.store(tail, std::memory_order_release);
}

void MidiTrack::renderLive(std::size_t numFrames, bool audible, std::span<float> outMono) noexcept {
    const std::size_t n = std::min(numFrames, outMono.size());
    std::fill_n(outMono.begin(), n, 0.0f);
    applySynthWanted();
    // A muted track keeps playing its live notes, only silently: unmuting while a key is held brings the note back.
    lastAudible_ = audible;
    applyLive(true);
    synth_.renderBlock(outMono.first(n), n);
    if (!audible) std::fill_n(outMono.begin(), n, 0.0f);
    sounding_.store(synth_.anyActive(), std::memory_order_relaxed);
}

bool MidiTrack::liveBusy() const noexcept {
    return sounding_.load(std::memory_order_relaxed) ||
           liveHead_.load(std::memory_order_acquire) != liveTail_.load(std::memory_order_relaxed);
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

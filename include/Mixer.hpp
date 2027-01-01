#pragma once

#include <algorithm>

#include "AudioTrack.hpp"
#include "AutomationRecording.hpp"
#include "AutomationRig.hpp"
#include "MidiTrack.hpp"
#include "ClapHost.hpp"
#include "FxChain.hpp"
#include "TrackInput.hpp"
#include "LatencyCompensator.hpp"
#include "MidiInput.hpp"
#include "Transport.hpp"

#include <atomic>
#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <vector>
#include <array>
#include <cstdint>
#include <stdexcept>

// Sends and return buses are fixed arrays (nothing is allocated on the audio thread); how many of them
// are in use is a count that starts at the default and grows when the user adds one.
static constexpr std::size_t kMaxSendsPerTrack = 16;
static constexpr std::size_t kDefaultSendSlots = 4;
static constexpr std::size_t kMaxReturnBuses = 16;
// The master fader's top (the UI's fader and the master lane share it).
static constexpr float kMasterGainMax = 1.5f;
static constexpr std::size_t kDefaultReturnBuses = 4;
static constexpr std::size_t kMaxBusNameBytes = 31;   // fits a mixer strip's name box (UiSnapshot name[32])
static constexpr std::size_t kMaxTracks = 32;

struct SendSlot {
    std::atomic<std::size_t> busIndex{0};
    std::atomic<float> level{0.0f};
    std::atomic<bool> enabled{false};
    std::atomic<bool> preFader{false};

    void configure(std::size_t bus, float sendLevel, bool isEnabled, bool isPreFader = false) noexcept {
        busIndex.store(bus, std::memory_order_release);
        level.store(sendLevel < 0.0f ? 0.0f : sendLevel, std::memory_order_release);
        preFader.store(isPreFader, std::memory_order_release);
        enabled.store(isEnabled, std::memory_order_release);
    }
};

struct PeakMeter {
    std::atomic<float> left{0.0f};
    std::atomic<float> right{0.0f};

    void recordBlock(std::span<const float> leftSamples, std::span<const float> rightSamples) noexcept;
    void decay(float factor) noexcept;
    void reset() noexcept;

    [[nodiscard]] float peakLeft() const noexcept {
        return left.load(std::memory_order_acquire);
    }

    [[nodiscard]] float peakRight() const noexcept {
        return right.load(std::memory_order_acquire);
    }
};

// What the audio thread remembers about the knobs of one track or bus, to notice a hand moving one that no lane
// drives (the Auto button, see Mixer::applyAutomation). Audio thread only.
struct KnobWatch {
    static constexpr std::size_t kFxKnobs = 8;   // the first knobs of each effect are watched
    // gain, pan, mute, sends, effect knobs, then a MIDI track's pedal, pitch wheel and mod wheel
    static constexpr std::size_t kMidiBase = 3 + kMaxSendsPerTrack + kMaxFxSlots * kFxKnobs;
    static constexpr std::size_t kCount = kMidiBase + 3;
    static constexpr std::size_t kClapTouched = 8;
    std::array<float, kCount> value{};
    std::array<std::uint8_t, kCount> state{};   // 0 no value yet, 1 seen, 2 moved by hand (reported until playback stops)
    struct ClapTouched {
        std::uint8_t slot{0};
        std::uint32_t id{0};
        float value{0.0f};
    };
    std::array<ClapTouched, kClapTouched> clap{};
    std::size_t clapCount{0};
    void reset() noexcept {
        state.fill(0);
        clapCount = 0;
    }
};

struct ReturnBus {
    std::atomic<float> gain{1.0f};
    std::atomic<float> pan{0.0f};
    std::atomic<bool> mute{false};
    std::atomic<ClapPluginInstance*> clapPlugin{nullptr};
    FxChain fx;   // built-in effects, after the CLAP plugin and before the bus fader
    AutomationRig automation;   // the lanes that move this bus's knobs while it plays (publish: UI thread)
    bool automationOpen{false};   // the timeline shows this bus's automation lanes. UI thread only.
    bool isMaster{false};         // the master strip (Mixer::masterStrip): only a gain lane makes sense there; it moves the engine's master gain
    KnobWatch watch;
    // Plugin delay compensation: holds the bus back so it lines up with the slowest bus. Audio thread only.
    SampleDelayLine compDelay;
    bool compDelayHot{false};   // the delay line holds sound (to be cleared when the bus is skipped)

    std::vector<float> accumLeft;
    std::vector<float> accumRight;

    PeakMeter meter;

    void setClapPlugin(ClapPluginInstance* plugin) noexcept {
        clapPlugin.store(plugin, std::memory_order_release);
    }

    [[nodiscard]] ClapPluginInstance* getClapPlugin() const noexcept {
        return clapPlugin.load(std::memory_order_acquire);
    }

    void setGain(float newGain) noexcept {
        gain.store(newGain < 0.0f ? 0.0f : newGain, std::memory_order_release);
    }

    [[nodiscard]] float getGain() const noexcept {
        return gain.load(std::memory_order_acquire);
    }

    void setPan(float newPan) noexcept {
        if (newPan < -1.0f) newPan = -1.0f;
        if (newPan > 1.0f) newPan = 1.0f;
        pan.store(newPan, std::memory_order_release);
    }

    [[nodiscard]] float getPan() const noexcept {
        return pan.load(std::memory_order_acquire);
    }

    void setMute(bool muted) noexcept {
        mute.store(muted, std::memory_order_release);
    }

    [[nodiscard]] bool isMuted() const noexcept {
        return mute.load(std::memory_order_acquire);
    }

    [[nodiscard]] float peakLeft() const noexcept { return meter.peakLeft(); }
    [[nodiscard]] float peakRight() const noexcept { return meter.peakRight(); }
};

enum class TrackKind : std::uint8_t { Audio, Midi };

struct MixerTrack {
    std::unique_ptr<AudioTrack> track;

    // Midi tracks also own an (empty) AudioTrack, so they have the same fader, pan, mute,
    // solo and meter. `midi` is null on audio tracks.
    TrackKind kind{TrackKind::Audio};
    std::unique_ptr<MidiTrack> midi;
    [[nodiscard]] bool isMidi() const noexcept { return kind == TrackKind::Midi && midi != nullptr; }
    std::array<SendSlot, kMaxSendsPerTrack> sends{};
    // How many send slots the UI shows (UI thread only). The audio thread looks at all of them: an
    // unused slot is off.
    std::size_t sendSlots{kDefaultSendSlots};

    std::atomic<float> gain{1.0f};
    std::atomic<float> pan{0.0f}; // -1.0f (left) .. 0.0f (center) .. +1.0f (right)
    std::atomic<bool> mute{false};
    std::atomic<bool> solo{false};
    std::atomic<bool> removed{false};
    std::atomic<ClapPluginInstance*> clapPlugin{nullptr};
    FxChain fx;   // built-in effects, after the CLAP plugin and before the sends and the fader
    AutomationRig automation;   // the lanes that move this track's knobs while it plays (publish: UI thread)
    // Plugin delay compensation: holds the track back (after its effects, before its sends and fader) so it
    // lines up with the slowest track. Audio thread only.
    SampleDelayLine compDelay;
    bool compDelayHot{false};   // the delay line holds sound (to be cleared when the track is skipped)
    std::uint8_t colour{0};   // palette index for the UI (0 = none). UI thread only.
    bool collapsed{false};    // timeline lane folded to a thin strip. UI thread only.
    TrackInput input;         // where a take on this track comes from (audio channels / MIDI source and channel). UI thread only.
    bool recArm{false};       // the track's record dot is on: Record puts a take here (one track at a time). UI thread only.
    bool automationOpen{false};   // the timeline shows this track's automation lanes under it. UI thread only.
    KnobWatch watch;
    float laneHeight{0.0f};   // timeline lane height in pixels, 0 = the default. UI thread only.

    explicit MixerTrack(std::string name = "Track")
        : track(std::make_unique<AudioTrack>(std::move(name))) {}

    PeakMeter meter;

    void setClapPlugin(ClapPluginInstance* plugin) noexcept {
        clapPlugin.store(plugin, std::memory_order_release);
    }

    [[nodiscard]] ClapPluginInstance* getClapPlugin() const noexcept {
        return clapPlugin.load(std::memory_order_acquire);
    }

    [[nodiscard]] float peakLeft() const noexcept { return meter.peakLeft(); }
    [[nodiscard]] float peakRight() const noexcept { return meter.peakRight(); }

    void setGain(float newGain) noexcept {
        gain.store(newGain < 0.0f ? 0.0f : newGain, std::memory_order_release);
    }

    [[nodiscard]] float getGain() const noexcept {
        return gain.load(std::memory_order_acquire);
    }

    void setPan(float newPan) noexcept {
        if (newPan < -1.0f) newPan = -1.0f;
        if (newPan > 1.0f) newPan = 1.0f;
        pan.store(newPan, std::memory_order_release);
    }

    [[nodiscard]] float getPan() const noexcept {
        return pan.load(std::memory_order_acquire);
    }

    void setMute(bool muted) noexcept {
        mute.store(muted, std::memory_order_release);
    }

    [[nodiscard]] bool isMuted() const noexcept {
        return mute.load(std::memory_order_acquire);
    }

    void setSolo(bool soloed) noexcept {
        solo.store(soloed, std::memory_order_release);
    }

    [[nodiscard]] bool isSolo() const noexcept {
        return solo.load(std::memory_order_acquire);
    }

    void markRemoved() noexcept {
        removed.store(true, std::memory_order_release);
        mute.store(true, std::memory_order_release);
        solo.store(false, std::memory_order_release);
    }

    [[nodiscard]] bool isRemoved() const noexcept {
        return removed.load(std::memory_order_acquire);
    }

    [[nodiscard]] std::size_t sendCount() const noexcept { return kMaxSendsPerTrack; }

    [[nodiscard]] SendSlot& sendAt(std::size_t index) {
        return sends.at(index);
    }

    [[nodiscard]] const SendSlot& sendAt(std::size_t index) const {
        return sends.at(index);
    }
};

class Mixer {
public:
    Mixer() { master_.isMaster = true; }

    // Call on control/setup thread before real-time rendering to reserve scratch capacity.
    // `sampleRate` is for the synths of the MIDI tracks (existing ones are re-prepared).
    void prepare(std::size_t maxFrames, double sampleRate = 48000.0);

    // Where the MIDI tracks read their clips and the playhead from. Set before the audio engine
    // starts; without it MIDI tracks stay silent. The objects must outlive the mixer's use.
    void setMidiSource(MidiPatternStore* patterns, const Transport* transport) noexcept {
        midiPatterns_ = patterns;
        midiTransport_ = transport;
    }

    // Audio thread. Cuts the voices of every MIDI track: call it when playback stops.
    void silenceMidiTracks() noexcept;

    // Audio thread, transport stopped: a MIDI track has live notes waiting or still sounding. Then the callback renders
    // with `renderMaster(..., tailOnly = true, liveMidi = true)`: the clips stay silent, the live notes play.
    [[nodiscard]] bool liveMidiBusy() const noexcept;
    // Audio thread. Clears the tails of all effects (a delay's echoes): call it when playback stops, so
    // the next play does not start with the old echoes.
    void resetEffects() noexcept;
    // Audio thread (or while the engine is stopped), when playback starts: every automation lane takes its knob
    // over again, also one that was moved by hand during the last play (see applyAutomation).
    void restartAutomation() noexcept;
    // UI thread. What the audio thread recorded from armed lanes' knobs (see AutomationRecorder).
    [[nodiscard]] AutomationTakeRing& automationTakes() noexcept { return takeRing_; }
    // UI thread, every frame: is the mouse button held? A lane in Touch mode records only while it is.
    void setHandDown(bool down) noexcept { handDown_.store(down, std::memory_order_relaxed); }
    // UI thread, every frame: the Auto button. While it is on and the song plays, a knob that no lane drives and that
    // is moved by hand is recorded too (the recorder makes a lane for it when playback stops).
    void setAutoRecord(bool on) noexcept { autoRecord_.store(on, std::memory_order_relaxed); }
    // Audio thread. True when any track or return bus has an effect (so a tail may be ringing).
    [[nodiscard]] bool hasEffects() const noexcept;
    // UI thread, once a frame. Lets the level bars of the tracks and the return buses fall.
    void decayMeters(float factor) noexcept;

    // Optional per-block MIDI, Transport, and steady-clock context for hosted CLAP plugins.
    void setBlockContext(
        std::span<const MidiEvent> midiEvents,
        const Transport* transport = nullptr,
        std::size_t transportBlockStartFrame = 0,
        std::int64_t steadyTimeSamples = 0
    ) noexcept;

    void clearBlockContext() noexcept;

    // Call on control/setup thread when not concurrently iterating from the audio thread.
    MixerTrack& addTrack(std::string name = "Track");
    // Same as addTrack, but the track holds MIDI clips (see MidiTrack).
    MixerTrack& addMidiTrack(std::string name = "MIDI");
    // A copy of a track, added at the end: same name plus the given suffix, clips, gain, pan,
    // mute and sends. Not solo, and not a hosted plugin (an instance cannot be shared). Audio
    // clips point at the same sample data; MIDI clips use the same patterns. The copy is built
    // completely before it is published, so the audio thread never sees it half done.
    // Control (UI) thread only. Throws std::out_of_range for a bad or removed index,
    // std::length_error when the mixer is full.
    MixerTrack& duplicateTrack(std::size_t index, const std::string& nameSuffix = " copy");
    // Hands a track over to the caller / takes it back (for undoing and redoing "add track").
    // detachLastTrack() must only be called while the audio engine is stopped: it frees the slot
    // the audio thread may be reading. attachTrack() is safe at any time, like addTrack().
    // Control (UI) thread only. attachTrack() throws std::length_error when the mixer is full.
    [[nodiscard]] std::unique_ptr<MixerTrack> detachLastTrack();
    MixerTrack& attachTrack(std::unique_ptr<MixerTrack> track);
    void clearTracks();

    [[nodiscard]] std::size_t trackCount() const noexcept { return trackCount_.load(std::memory_order_acquire); }
    [[nodiscard]] MixerTrack& trackAt(std::size_t index) {
        if (index >= trackCount()) throw std::out_of_range("Mixer::trackAt");
        return *tracks_[index];
    }
    [[nodiscard]] const MixerTrack& trackAt(std::size_t index) const {
        if (index >= trackCount()) throw std::out_of_range("Mixer::trackAt");
        return *tracks_[index];
    }

    [[nodiscard]] float masterPeakLeft() const noexcept { return masterMeter_.peakLeft(); }
    [[nodiscard]] float masterPeakRight() const noexcept { return masterMeter_.peakRight(); }

    // The return buses in use (the audio thread only runs these). Starts at kDefaultReturnBuses.
    [[nodiscard]] std::size_t returnBusCount() const noexcept { return returnBusesInUse_.load(std::memory_order_acquire); }
    // Clamped to kDefaultReturnBuses..kMaxReturnBuses. A new bus's buffers are ready since prepare().
    void setReturnBusCount(std::size_t count) noexcept {
        returnBusesInUse_.store(std::clamp(count, kDefaultReturnBuses, kMaxReturnBuses), std::memory_order_release);
    }

    // UI / control thread. The samples a track's (or a return bus's) sound is delayed by before it leaves: its
    // effects (FxChain::latencySamples) plus its hosted plugin, if one is attached. 0 for a bad index.
    [[nodiscard]] std::uint32_t trackLatencySamples(std::size_t index) const;
    [[nodiscard]] std::uint32_t busLatencySamples(std::size_t index) const;
    // UI / control thread. Asks every effect for its latency again and adds each chain up (a plugin said
    // its latency changed). The audio thread picks the new numbers up on its next block.
    void updateAllLatencies();

    // Any thread. How late the whole mix comes out because of plugin delay compensation, in samples: every
    // track is held back to the slowest track's chain, every bus to the slowest bus, and the tracks wait for
    // the buses. It is the slowest track chain plus the slowest bus chain (effects only: a hosted plugin
    // attached with setClapPlugin() is not part of it). 0 when no effect has latency.
    [[nodiscard]] std::uint32_t totalLatencySamples() const noexcept;

    // Index kMaxReturnBuses is the master strip (it carries the master's automation lanes, nothing else).
    [[nodiscard]] ReturnBus& returnBusAt(std::size_t index) {
        return index == kMaxReturnBuses ? master_ : returnBuses_.at(index);
    }

    [[nodiscard]] const ReturnBus& returnBusAt(std::size_t index) const {
        return index == kMaxReturnBuses ? master_ : returnBuses_.at(index);
    }

    [[nodiscard]] ReturnBus& masterStrip() noexcept { return master_; }
    [[nodiscard]] const ReturnBus& masterStrip() const noexcept { return master_; }

    // The master fader's value (the audio engine owns it); the master lane writes it. Call once before the audio starts.
    void attachMasterGain(std::atomic<float>* gain) noexcept { masterGainRef_.store(gain, std::memory_order_release); }

    // The names of the return buses. UI thread only (the audio thread never reads them).
    // Empty = not named: busName() then gives "Bus N".
    [[nodiscard]] const std::string& busCustomName(std::size_t index) const { return busNames_.at(index); }
    [[nodiscard]] std::string busName(std::size_t index) const {
        const std::string& custom = busNames_.at(index);
        return custom.empty() ? "Bus " + std::to_string(index + 1) : custom;
    }
    // At most kMaxBusNameBytes bytes (cut on a character boundary).
    void setBusName(std::size_t index, std::string name) {
        if (name.size() > kMaxBusNameBytes) {
            std::size_t cut = kMaxBusNameBytes;
            while (cut > 0 && (static_cast<unsigned char>(name[cut]) & 0xC0) == 0x80) --cut;
            name.resize(cut);
        }
        busNames_.at(index) = std::move(name);
    }

    void resetAllPeaks() noexcept {
        masterMeter_.reset();
        for (auto& bus : returnBuses_) {
            bus.meter.reset();
        }
        const std::size_t count = trackCount();
        for (std::size_t i = 0; i < count; ++i) {
            if (tracks_[i]) tracks_[i]->meter.reset();
        }
    }

    // Real-time audio thread entry point: zeroes masterLeft/masterRight,
    // renders active tracks (including any attached CLAP plugins), applies gain + constant-power pan,
    // processes return buses (including any attached CLAP plugins), and sums into master.
    // Performs zero heap allocations and zero locks.
    void renderMaster(
        std::size_t startFrame,
        std::size_t numFrames,
        std::span<float> masterLeft,
        std::span<float> masterRight,
        bool tailOnly = false,
        bool liveMidi = false
    ) noexcept;

    // UI thread. Would listening to track `source` in an effect of track `dest` make a loop (the source
    // listens, through its own effects, to `dest` again)? A track listening to itself is a loop too.
    [[nodiscard]] bool sidechainWouldLoop(std::size_t dest, std::size_t source) const noexcept;

    bool removeTrack(std::size_t index) noexcept;
    void purgeRemovedTracks();

private:
    // The extra delay each part gets so everything reaches the master at the same time (see
    // totalLatencySamples). Worked out from the chains' latencies, no locks, no allocation.
    struct CompensationPlan {
        std::array<std::uint32_t, kMaxTracks> track{};
        std::array<std::uint32_t, kMaxReturnBuses> bus{};
        std::uint32_t slowestTrack{0};   // how late every track is once it is held back (what a bus input gets)
        std::uint32_t direct{0};   // the direct track sum waits for the slowest bus
        std::uint32_t total{0};
    };
    [[nodiscard]] std::size_t compensationCapacity() const noexcept;   // frames, from the sample rate
    void planCompensation(std::size_t trackCount, std::size_t busCount, CompensationPlan& plan) const noexcept;
    // Audio thread, once a block while playing: moves the knobs the automation lanes point at to their value
    // for this block (see the .cpp for which moment of the song each knob reads).
    void applyAutomation(std::size_t startFrame, std::size_t numFrames, std::size_t trackCount, std::size_t busCount,
                         const CompensationPlan& plan) noexcept;

    AutomationTakeRing takeRing_;
    std::atomic<bool> handDown_{false};
    std::atomic<bool> autoRecord_{false};
    std::array<std::unique_ptr<MixerTrack>, kMaxTracks> tracks_{};
    std::atomic<std::size_t> trackCount_{0};
    std::vector<float> scratchLeft_;
    std::vector<float> scratchRight_;
    std::vector<float> scratchMono_;   // a MIDI track's synth output before it goes to the strip
    // Each track's sound after its fader, kept for the effects that listen to it (sidechain).
    std::array<std::vector<float>, kMaxTracks> sidechainL_{};
    std::array<std::vector<float>, kMaxTracks> sidechainR_{};
    SidechainTaps taps_{};
    // Plugin delay compensation of the direct track sum (it waits for the slowest bus). Audio thread only.
    SampleDelayLine directDelay_;
    bool directDelayHot_{false};
    std::vector<float> directLeft_;
    std::vector<float> directRight_;
    double sampleRate_{48000.0};
    std::size_t maxFrames_{1024};
    MidiPatternStore* midiPatterns_{nullptr};
    const Transport* midiTransport_{nullptr};

    std::array<ReturnBus, kMaxReturnBuses> returnBuses_{};
    ReturnBus master_{};   // not routed: holds the master fader's automation
    std::atomic<std::atomic<float>*> masterGainRef_{nullptr};
    std::array<std::string, kMaxReturnBuses> busNames_{};
    std::atomic<std::size_t> returnBusesInUse_{kDefaultReturnBuses};

    std::span<const MidiEvent> blockMidiEvents_{};
    const Transport* blockTransport_{nullptr};
    std::size_t blockTransportStartFrame_{0};
    std::int64_t blockSteadyTimeSamples_{0};

    PeakMeter masterMeter_;
};

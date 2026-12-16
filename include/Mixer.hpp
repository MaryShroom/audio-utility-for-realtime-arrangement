#pragma once

#include "AudioTrack.hpp"
#include "MidiTrack.hpp"
#include "ClapHost.hpp"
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

static constexpr std::size_t kMaxSendsPerTrack = 4;
static constexpr std::size_t kMaxReturnBuses = 4;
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

struct ReturnBus {
    std::atomic<float> gain{1.0f};
    std::atomic<float> pan{0.0f};
    std::atomic<bool> mute{false};
    std::atomic<ClapPluginInstance*> clapPlugin{nullptr};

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

    std::atomic<float> gain{1.0f};
    std::atomic<float> pan{0.0f}; // -1.0f (left) .. 0.0f (center) .. +1.0f (right)
    std::atomic<bool> mute{false};
    std::atomic<bool> solo{false};
    std::atomic<bool> removed{false};
    std::atomic<ClapPluginInstance*> clapPlugin{nullptr};
    std::uint8_t colour{0};   // palette index for the UI (0 = none). UI thread only.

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
    Mixer() = default;

    // Call on control/setup thread before real-time rendering to reserve scratch capacity.
    void prepare(std::size_t maxFrames);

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

    // Audio thread. Gathers the NoteOn / NoteOff events of every audible MIDI track for the
    // block, sorted by time, into `out`. Mute and solo work as for audio. If `out` is too small,
    // notes are missed but NoteOffs are kept first; the result says when that happened and when
    // a NoteOff was lost anyway (then silence the synth). Zero heap allocations and zero locks.
    [[nodiscard]] MidiCollectResult collectMidiEvents(
        MidiPatternStore& patterns,
        const Transport& transport,
        std::size_t startFrame,
        std::size_t numFrames,
        double sampleRate,
        std::span<MidiEvent> out
    ) const noexcept;

    // Changes whenever a MIDI track's clip list is edited or a MIDI track becomes audible or
    // silent (mute / solo / removal). Compare with the previous value: when it differs, notes
    // that are still sounding may never get their NoteOff, so release them.
    [[nodiscard]] std::uint64_t midiStateSignature() const noexcept;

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

    [[nodiscard]] std::size_t returnBusCount() const noexcept { return returnBuses_.size(); }

    [[nodiscard]] ReturnBus& returnBusAt(std::size_t index) {
        return returnBuses_.at(index);
    }

    [[nodiscard]] const ReturnBus& returnBusAt(std::size_t index) const {
        return returnBuses_.at(index);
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
        std::span<float> masterRight
    ) noexcept;

    bool removeTrack(std::size_t index) noexcept;
    void purgeRemovedTracks();

private:
    std::array<std::unique_ptr<MixerTrack>, kMaxTracks> tracks_{};
    std::atomic<std::size_t> trackCount_{0};
    std::vector<float> scratchLeft_;
    std::vector<float> scratchRight_;

    std::array<ReturnBus, kMaxReturnBuses> returnBuses_{};

    std::span<const MidiEvent> blockMidiEvents_{};
    const Transport* blockTransport_{nullptr};
    std::size_t blockTransportStartFrame_{0};
    std::int64_t blockSteadyTimeSamples_{0};

    PeakMeter masterMeter_;
};

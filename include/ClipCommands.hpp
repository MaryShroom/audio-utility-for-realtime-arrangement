#pragma once

#include "AudioClip.hpp"
#include "AudioTrack.hpp"
#include "MidiTrack.hpp"
#include "Mixer.hpp"
#include "UndoStack.hpp"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class SetAudioClipCommand final : public Command {
public:
    SetAudioClipCommand(
        std::vector<AudioClip>& clips,
        std::size_t index,
        AudioClip newClip,
        std::string cmdLabel = "Edit Clip"
    )
        : clips_(clips),
          index_(index),
          valid_(index < clips.size()),
          before_(valid_ ? clips[index] : AudioClip{}),
          after_(std::move(newClip)),
          label_(std::move(cmdLabel)) {}

    [[nodiscard]] std::string label() const override { return label_; }

    void execute() override {
        if (valid_ && index_ < clips_.size()) clips_[index_] = after_;
    }

    void undo() override {
        if (valid_ && index_ < clips_.size()) clips_[index_] = before_;
    }

private:
    std::vector<AudioClip>& clips_;
    std::size_t index_{0};
    bool valid_{false};
    AudioClip before_;
    AudioClip after_;
    std::string label_;
};

// Replaces a whole track's clip list (move, trim, split, delete, duplicate). Undo puts the old
// list back. The track must outlive the command: clear the undo stack when tracks are removed.
class SetTrackClipsCommand final : public Command {
public:
    SetTrackClipsCommand(
        AudioTrack& track,
        std::vector<AudioClip> before,
        std::vector<AudioClip> after,
        std::string cmdLabel
    )
        : track_(&track),
          before_(std::move(before)),
          after_(std::move(after)),
          label_(std::move(cmdLabel)) {}

    [[nodiscard]] std::string label() const override { return label_; }
    void execute() override { if (track_) track_->setClips(after_); }
    void undo() override { if (track_) track_->setClips(before_); }

private:
    AudioTrack* track_;
    std::vector<AudioClip> before_;
    std::vector<AudioClip> after_;
    std::string label_;
};

// Several tracks changed by one edit (a clip moved from one track to another). Undo restores all.
class SetTracksClipsCommand final : public Command {
public:
    struct Entry {
        AudioTrack* track;
        std::vector<AudioClip> before;
        std::vector<AudioClip> after;
    };

    SetTracksClipsCommand(std::vector<Entry> entries, std::string cmdLabel)
        : entries_(std::move(entries)), label_(std::move(cmdLabel)) {}

    [[nodiscard]] std::string label() const override { return label_; }
    void execute() override { for (Entry& e : entries_) if (e.track) e.track->setClips(e.after); }
    void undo() override { for (Entry& e : entries_) if (e.track) e.track->setClips(e.before); }

private:
    std::vector<Entry> entries_;
    std::string label_;
};

// Replaces the clip list of several MIDI tracks in one undo step (moving a MIDI clip to another track).
class SetMidiTracksInstancesCommand final : public Command {
public:
    struct Entry {
        MidiTrack* track;
        std::vector<MidiClipInstance> before;
        std::vector<MidiClipInstance> after;
    };

    SetMidiTracksInstancesCommand(std::vector<Entry> entries, std::string cmdLabel)
        : entries_(std::move(entries)), label_(std::move(cmdLabel)) {}

    [[nodiscard]] std::string label() const override { return label_; }
    void execute() override { for (Entry& e : entries_) if (e.track) e.track->setInstances(e.after); }
    void undo() override { for (Entry& e : entries_) if (e.track) e.track->setInstances(e.before); }

private:
    std::vector<Entry> entries_;
    std::string label_;
};

// Renames a track. The track must outlive the command: clear the undo stack when tracks are removed.
class RenameTrackCommand final : public Command {
public:
    RenameTrackCommand(AudioTrack& track, std::string before, std::string after)
        : track_(&track), before_(std::move(before)), after_(std::move(after)) {}

    [[nodiscard]] std::string label() const override { return "Rename Track"; }
    void execute() override { if (track_) track_->setName(after_); }
    void undo() override { if (track_) track_->setName(before_); }

private:
    AudioTrack* track_;
    std::string before_;
    std::string after_;
};

// Changes a track's colour (a palette index, 0 = none). The track must outlive the command: clear
// the undo stack when tracks are removed.
class SetTrackColourCommand final : public Command {
public:
    SetTrackColourCommand(MixerTrack& track, std::uint8_t before, std::uint8_t after)
        : track_(&track), before_(before), after_(after) {}

    [[nodiscard]] std::string label() const override { return "Track Colour"; }
    void execute() override { if (track_) track_->colour = after_; }
    void undo() override { if (track_) track_->colour = before_; }

private:
    MixerTrack* track_;
    std::uint8_t before_;
    std::uint8_t after_;
};

// Sets one of a track's mixer values: volume, pan, mute or solo (a bool is 0 or 1). The value
// may already be set when the command runs (a slider drag); executing it again is harmless. The
// track must outlive the command: clear the undo stack when tracks are removed.
class SetTrackMixCommand final : public Command {
public:
    enum class Kind { Volume, Pan, Mute, Solo };

    SetTrackMixCommand(MixerTrack& track, Kind kind, float before, float after)
        : track_(&track), kind_(kind), before_(before), after_(after) {}

    [[nodiscard]] std::string label() const override {
        switch (kind_) {
            case Kind::Volume: return "Track Volume";
            case Kind::Pan: return "Track Pan";
            case Kind::Mute: return "Mute Track";
            case Kind::Solo: return "Solo Track";
        }
        return "Track";
    }
    void execute() override { apply(after_); }
    void undo() override { apply(before_); }

private:
    void apply(float v) noexcept {
        if (!track_) return;
        switch (kind_) {
            case Kind::Volume: track_->setGain(v); break;
            case Kind::Pan: track_->setPan(v); break;
            case Kind::Mute: track_->setMute(v != 0.0f); break;
            case Kind::Solo: track_->setSolo(v != 0.0f); break;
        }
    }

    MixerTrack* track_;
    Kind kind_;
    float before_;
    float after_;
};

// Changes a MIDI track's synth sound (waveform / envelope). A slider drag sets the sound live and makes one of these
// when it ends, so executing it again is harmless.
class SetSynthCommand final : public Command {
public:
    SetSynthCommand(MidiTrack& midi, SynthSettings before, SynthSettings after, std::string label)
        : midi_(&midi), before_(before), after_(after), label_(std::move(label)) {}

    [[nodiscard]] std::string label() const override { return label_; }
    void execute() override { if (midi_) midi_->setSynthSettings(after_); }
    void undo() override { if (midi_) midi_->setSynthSettings(before_); }

private:
    MidiTrack* midi_;
    SynthSettings before_;
    SynthSettings after_;
    std::string label_;
};

// Changes where a track records from (audio channels / MIDI source and channel).
class SetTrackInputCommand final : public Command {
public:
    SetTrackInputCommand(MixerTrack& track, TrackInput before, TrackInput after, std::string label)
        : track_(&track), before_(std::move(before)), after_(std::move(after)), label_(std::move(label)) {}

    [[nodiscard]] std::string label() const override { return label_; }
    void execute() override { if (track_) track_->input = after_; }
    void undo() override { if (track_) track_->input = before_; }

private:
    MixerTrack* track_;
    TrackInput before_;
    TrackInput after_;
    std::string label_;
};

// Replaces a track's automation lanes (adding, moving or deleting a point, changing a shape). The curve
// may already be set when the command runs (a point drag publishes as it goes); executing again is harmless.
// The track must outlive the command: clear the undo stack when tracks are removed.
class SetAutomationCommand final : public Command {
public:
    SetAutomationCommand(MixerTrack& track, std::vector<AutomationLane> before, std::vector<AutomationLane> after,
                         std::string label)
        : SetAutomationCommand(track.automation, std::move(before), std::move(after), std::move(label)) {}
    // The same for a return bus (or anything else that owns a rig).
    SetAutomationCommand(AutomationRig& rig, std::vector<AutomationLane> before, std::vector<AutomationLane> after,
                         std::string label)
        : rig_(&rig), before_(std::move(before)), after_(std::move(after)), label_(std::move(label)) {}

    [[nodiscard]] std::string label() const override { return label_; }
    void execute() override { rig_->publish(after_); }
    void undo() override { rig_->publish(before_); }

private:
    AutomationRig* rig_;
    std::vector<AutomationLane> before_;
    std::vector<AutomationLane> after_;
    std::string label_;
};

// What a recording of knob moves changed: the lanes of several tracks / buses, one undo step. The rigs (their
// tracks or buses) must outlive the command, like for SetAutomationCommand.
class RecordAutomationCommand final : public Command {
public:
    struct Change {
        AutomationRig* rig{nullptr};
        std::vector<AutomationLane> before;
        std::vector<AutomationLane> after;
    };
    explicit RecordAutomationCommand(std::vector<Change> changes) : changes_(std::move(changes)) {}

    [[nodiscard]] std::string label() const override { return "Record Automation"; }
    void execute() override { for (Change& c : changes_) c.rig->publish(c.after); }
    void undo() override { for (Change& c : changes_) c.rig->publish(c.before); }

private:
    std::vector<Change> changes_;
};

// Everything one send slot holds.
struct SendSettings {
    std::size_t bus{0};
    float level{0.0f};
    bool enabled{false};
    bool preFader{false};

    [[nodiscard]] static SendSettings of(const SendSlot& slot) noexcept {
        return SendSettings{slot.busIndex.load(std::memory_order_acquire), slot.level.load(std::memory_order_acquire),
                            slot.enabled.load(std::memory_order_acquire), slot.preFader.load(std::memory_order_acquire)};
    }
};

// Changes one send slot of a track (on / off, bus, level, pre / post fader). The value may already
// be set when the command runs (a slider drag). The track must outlive the command: clear the undo
// stack when tracks are removed.
class SetSendCommand final : public Command {
public:
    SetSendCommand(MixerTrack& track, std::size_t slot, SendSettings before, SendSettings after)
        : track_(&track), slot_(slot), before_(before), after_(after) {}

    [[nodiscard]] std::string label() const override { return "Track Send"; }
    void execute() override { apply(after_); }
    void undo() override { apply(before_); }

private:
    void apply(const SendSettings& v) noexcept {
        if (track_ && slot_ < kMaxSendsPerTrack) track_->sends[slot_].configure(v.bus, v.level, v.enabled, v.preFader);
    }

    MixerTrack* track_;
    std::size_t slot_;
    SendSettings before_;
    SendSettings after_;
};

// Shows one more (or one fewer) send slot on a track. Undo only takes back a slot nothing was done to
// since (the undo steps after it are taken back first), so a hidden slot is always off.
class SetSendSlotCountCommand final : public Command {
public:
    SetSendSlotCountCommand(MixerTrack& track, std::size_t before, std::size_t after)
        : track_(&track), before_(before), after_(after) {}

    [[nodiscard]] std::string label() const override { return "Add Send"; }
    void execute() override { if (track_) track_->sendSlots = std::min(after_, kMaxSendsPerTrack); }
    void undo() override { if (track_) track_->sendSlots = std::min(before_, kMaxSendsPerTrack); }

private:
    MixerTrack* track_;
    std::size_t before_;
    std::size_t after_;
};

// Adds one more return bus (or takes it back). The mixer must outlive the command.
class SetReturnBusCountCommand final : public Command {
public:
    SetReturnBusCountCommand(Mixer& mixer, std::size_t before, std::size_t after)
        : mixer_(&mixer), before_(before), after_(after) {}

    [[nodiscard]] std::string label() const override { return "Add Return Bus"; }
    void execute() override { if (mixer_) mixer_->setReturnBusCount(after_); }
    void undo() override { if (mixer_) mixer_->setReturnBusCount(before_); }

private:
    Mixer* mixer_;
    std::size_t before_;
    std::size_t after_;
};

// A return bus's volume, pan or mute (one finished drag or click). The mixer must outlive the command.
class SetBusMixCommand final : public Command {
public:
    enum class Kind { Volume, Pan, Mute };

    SetBusMixCommand(ReturnBus& bus, Kind kind, float before, float after)
        : bus_(&bus), kind_(kind), before_(before), after_(after) {}

    [[nodiscard]] std::string label() const override {
        switch (kind_) {
            case Kind::Volume: return "Bus Volume";
            case Kind::Pan: return "Bus Pan";
            case Kind::Mute: return "Mute Bus";
        }
        return "Bus";
    }
    void execute() override { apply(after_); }
    void undo() override { apply(before_); }

private:
    void apply(float v) noexcept {
        if (!bus_) return;
        switch (kind_) {
            case Kind::Volume: bus_->setGain(v); break;
            case Kind::Pan: bus_->setPan(v); break;
            case Kind::Mute: bus_->setMute(v != 0.0f); break;
        }
    }

    ReturnBus* bus_;
    Kind kind_;
    float before_;
    float after_;
};

// Puts an effect into a slot of a track's or a return bus's chain, or takes it out again. While the
// effect is out of the chain the command owns it, so undo and redo bring back the same settings.
// The chain (its track or bus) must outlive the command.
class FxSlotCommand final : public Command {
public:
    enum class Mode { Add, Remove };

    // Mode::Add: `effect` goes into `slot` on execute. Mode::Remove: pass null; execute takes it out.
    // `rig`: the automation lanes of the track or bus the chain belongs to (may be null). Removing an effect takes
    // the lanes that moved its knobs along (they would only show "(unavailable)"); undo brings them back.
    FxSlotCommand(FxChain& chain, std::size_t slot, Mode mode, std::unique_ptr<AudioEffect> effect, AutomationRig* rig = nullptr)
        : chain_(&chain), slot_(slot), mode_(mode), effect_(std::move(effect)), rig_(rig) {}

    [[nodiscard]] std::string label() const override { return mode_ == Mode::Add ? "Add Effect" : "Remove Effect"; }
    void execute() override { mode_ == Mode::Add ? putIn() : takeOut(); }
    void undo() override { mode_ == Mode::Add ? takeOut() : putIn(); }

private:
    void putIn() {
        if (!effect_) return;
        chain_->insert(slot_, std::move(effect_));
        if (lanesDropped_ && rig_ != nullptr) rig_->publish(lanesBefore_);   // (nothing else can have changed them since: undo is in order)
        lanesDropped_ = false;
    }
    void takeOut() {
        if (effect_) return;
        effect_ = chain_->remove(slot_);
        if (!effect_ || mode_ != Mode::Remove || rig_ == nullptr || rig_->empty()) return;
        lanesBefore_ = rig_->lanesCopy();
        std::vector<AutomationLane> kept;
        for (const AutomationLane& lane : lanesBefore_) {
            const AutomationTarget t = lane.target();
            const bool theirs = (t.kind == AutomationTarget::Kind::EffectParam || t.kind == AutomationTarget::Kind::ClapParam) &&
                                t.index == static_cast<int>(slot_);
            if (!theirs) kept.push_back(lane);
        }
        if (kept.size() == lanesBefore_.size()) return;
        rig_->publish(std::move(kept));
        lanesDropped_ = true;
    }

    FxChain* chain_;
    std::size_t slot_;
    Mode mode_;
    std::unique_ptr<AudioEffect> effect_;   // set while the effect is out of the chain
    AutomationRig* rig_;
    std::vector<AutomationLane> lanesBefore_;   // all the lanes before the removal
    bool lanesDropped_{false};
};

// An effect moved to another place in the chain (the two slots swap).
class FxMoveCommand final : public Command {
public:
    // `rig`: the automation lanes of the track or bus the chain belongs to (may be null). The lanes of the two
    // effects follow them to their new slots, so a moved effect keeps its curves.
    FxMoveCommand(FxChain& chain, std::size_t a, std::size_t b, AutomationRig* rig = nullptr)
        : chain_(&chain), a_(a), b_(b), rig_(rig) {}

    [[nodiscard]] std::string label() const override { return "Move Effect"; }
    void execute() override { done_ = chain_->swapSlots(a_, b_); if (done_) swapLanes(); }
    void undo() override { if (done_) { chain_->swapSlots(a_, b_); swapLanes(); } }

private:
    // Lanes aimed at slot a now aim at slot b and the other way round (doing it twice puts them back).
    void swapLanes() {
        if (rig_ == nullptr || rig_->empty()) return;
        std::vector<AutomationLane> lanes = rig_->lanesCopy();
        for (AutomationLane& lane : lanes) {
            AutomationTarget t = lane.target();
            if (t.kind != AutomationTarget::Kind::EffectParam && t.kind != AutomationTarget::Kind::ClapParam) continue;
            if (t.index == static_cast<int>(a_)) lane.setTarget(t.withFxSlot(static_cast<int>(b_)));
            else if (t.index == static_cast<int>(b_)) lane.setTarget(t.withFxSlot(static_cast<int>(a_)));
        }
        rig_->publish(std::move(lanes));
    }

    FxChain* chain_;
    std::size_t a_, b_;
    AutomationRig* rig_;
    bool done_{false};   // false when the audio thread did not let go (nothing moved, nothing to undo)
};

// One effect's bypass, or one of its settings (one finished drag or click).
class FxSettingCommand final : public Command {
public:
    static constexpr std::size_t kBypass = static_cast<std::size_t>(-1);      // `param` for the bypass switch (0 / 1)
    static constexpr std::size_t kSidechain = static_cast<std::size_t>(-2);   // `param` for the sidechain source (track index, -1 = none)

    FxSettingCommand(FxChain& chain, std::size_t slot, std::size_t param, float before, float after)
        : chain_(&chain), slot_(slot), param_(param), before_(before), after_(after) {}

    [[nodiscard]] std::string label() const override {
        return param_ == kBypass ? "Bypass Effect" : param_ == kSidechain ? "Effect Sidechain" : "Effect Setting";
    }
    void execute() override { apply(after_); }
    void undo() override { apply(before_); }

private:
    void apply(float v) noexcept {
        AudioEffect* e = chain_->at(slot_);
        if (e == nullptr) return;
        if (param_ == kBypass) e->setBypassed(v != 0.0f);
        else if (param_ == kSidechain) e->setSidechainSource(static_cast<int>(v));
        else if (param_ < e->paramCount()) e->setParam(param_, v);
    }

    FxChain* chain_;
    std::size_t slot_;
    std::size_t param_;
    float before_;
    float after_;
};

// Renames a return bus (an empty name = back to "Bus N"). The mixer must outlive the command.
class RenameReturnBusCommand final : public Command {
public:
    RenameReturnBusCommand(Mixer& mixer, std::size_t bus, std::string before, std::string after)
        : mixer_(&mixer), bus_(bus), before_(std::move(before)), after_(std::move(after)) {}

    [[nodiscard]] std::string label() const override { return "Rename Bus"; }
    void execute() override { if (mixer_ && bus_ < kMaxReturnBuses) mixer_->setBusName(bus_, after_); }
    void undo() override { if (mixer_ && bus_ < kMaxReturnBuses) mixer_->setBusName(bus_, before_); }

private:
    Mixer* mixer_;
    std::size_t bus_;
    std::string before_;
    std::string after_;
};

// Deletes a pattern from the CLIPS list (it is only hidden: see MidiPatternStore::setRemoved).
// The store must outlive the command.
class RemovePatternCommand final : public Command {
public:
    RemovePatternCommand(MidiPatternStore& store, std::uint32_t id, std::string name)
        : store_(&store), id_(id), name_(std::move(name)) {}

    [[nodiscard]] std::string label() const override { return "Delete Pattern " + name_; }
    void execute() override { store_->setRemoved(id_, true); }
    void undo() override { store_->setRemoved(id_, false); }

private:
    MidiPatternStore* store_;
    std::uint32_t id_;
    std::string name_;
};

// Replaces a MIDI track's clip list (move, trim, split, delete, duplicate). Undo puts the old list
// back. The track must outlive the command: clear the undo stack when tracks are removed.
class SetMidiInstancesCommand final : public Command {
public:
    SetMidiInstancesCommand(
        MidiTrack& track,
        std::vector<MidiClipInstance> before,
        std::vector<MidiClipInstance> after,
        std::string cmdLabel
    )
        : track_(&track),
          before_(std::move(before)),
          after_(std::move(after)),
          label_(std::move(cmdLabel)) {}

    [[nodiscard]] std::string label() const override { return label_; }
    void execute() override { if (track_) track_->setInstances(after_); }
    void undo() override { if (track_) track_->setInstances(before_); }

private:
    MidiTrack* track_;
    std::vector<MidiClipInstance> before_;
    std::vector<MidiClipInstance> after_;
    std::string label_;
};

// Piano roll edit: swaps a pattern's whole note list (a drag, delete, cut or paste is one command).
// Publishes after each change so the audio thread hears it. The store must outlive the command.
class SetPatternNotesCommand final : public Command {
public:
    SetPatternNotesCommand(
        MidiPatternStore& store,
        std::uint32_t patternId,
        std::vector<MidiNote> before,
        std::vector<MidiNote> after,
        std::string cmdLabel = "Edit Notes",
        bool alreadyApplied = false   // true: the piano roll already made the edit, skip the first execute()
    )
        : store_(&store),
          id_(patternId),
          before_(std::move(before)),
          after_(std::move(after)),
          label_(std::move(cmdLabel)),
          skipNextExecute_(alreadyApplied) {}

    [[nodiscard]] std::string label() const override { return label_; }
    void execute() override {
        if (skipNextExecute_) { skipNextExecute_ = false; return; }   // keeps the selection
        apply(after_);
    }
    void undo() override { apply(before_); }

private:
    void apply(const std::vector<MidiNote>& notes) {
        if (!store_ || !store_->valid(id_)) return;
        store_->pattern(id_).notesMutable() = notes;
        store_->publish(id_);
    }

    MidiPatternStore* store_;
    std::uint32_t id_;
    std::vector<MidiNote> before_;
    std::vector<MidiNote> after_;
    std::string label_;
    bool skipNextExecute_{false};
};

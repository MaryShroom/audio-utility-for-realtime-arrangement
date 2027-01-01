#pragma once

#include <cstdint>
#include <string>
#include <string_view>

struct MixerTrack;
struct ReturnBus;

// What an automation lane controls, as a stable id. The id is a plain string, so it is what the project
// file stores (`"targetParam"`), and a string this version does not know is kept as it is and written back
// unchanged (the lane then does nothing). The id is relative to the owner of the lane: a track, or a
// return bus.
//
//   track.gain  track.pan  track.mute        the fader, pan and mute button (a bus lane: bus.gain ...)
//   midi.sustain  midi.bend  midi.mod         a MIDI track's sustain pedal (0 / 1), pitch wheel (-1..1 = +-2 semitones) and mod wheel (0..1)
//   send.<n>.level                           level of send slot n (0 based), tracks only
//   fx.<slot>.<type>.<name>                  a built-in effect's knob: slot 0..7, the effect's typeKey()
//                                            ("delay"), the knob's name as in project files ("Feedback")
//   fx.<slot>.clap.<plugin id>#<id>          a CLAP effect's parameter, by the plugin's id and the CLAP param id
//                                            (an older "fx.<slot>.clap.#<id>" has no plugin id: any plugin)
//
// Effects can be moved, so the slot alone is not enough: the type is part of the id, and a lane whose slot
// holds another effect type (or nothing) is not valid, it is kept and does nothing.
struct AutomationTarget {
    enum class Kind : std::uint8_t { Unknown, Gain, Pan, Mute, SendLevel, EffectParam, ClapParam, Sustain, PitchBend, ModWheel };

    Kind kind{Kind::Unknown};
    int index{0};               // SendLevel: the send slot. EffectParam / ClapParam: the effect slot.
    std::string effectType;     // EffectParam / ClapParam: AudioEffect::typeKey() ("delay", "clap")
    std::string paramName;      // EffectParam: the knob's name
    std::uint32_t clapParamId{0};   // ClapParam
    std::string clapPluginId;       // ClapParam: which plugin the id belongs to (empty: not known)
    std::string raw;            // Unknown: the text as read

    // Never fails: text that does not make sense becomes Kind::Unknown (with the text kept in `raw`).
    [[nodiscard]] static AutomationTarget parse(std::string_view text);
    [[nodiscard]] std::string toString() const;

    [[nodiscard]] static AutomationTarget fxParam(int slot, std::string type, std::string name);
    [[nodiscard]] static AutomationTarget sendLevel(int slot);
    [[nodiscard]] static AutomationTarget clapParam(int slot, std::string pluginId, std::uint32_t paramId);
    [[nodiscard]] static AutomationTarget simple(Kind kind);   // Gain, Pan, Mute, Sustain, PitchBend or ModWheel

    // The same knob after its effect moved to another slot (a lane follows its effect when the chain is
    // reordered). Other kinds come back unchanged.
    [[nodiscard]] AutomationTarget withFxSlot(int slot) const;

    [[nodiscard]] bool operator==(const AutomationTarget&) const = default;
};

// What a target is right now, for the UI (a label, the range of the lane) and the mixer (does it exist).
// Control / UI thread only: it looks at the effects.
struct AutomationTargetInfo {
    bool valid{false};          // false: no such knob now (effect moved or removed, unknown id, a CLAP parameter)
    bool toggle{false};         // on / off or a list of choices: only steps make sense (shape Hold)
    float minValue{0.0f};
    float maxValue{1.0f};
    float defaultValue{0.0f};
    std::string label;          // "Gain", "Send 2 level", "Delay: Feedback"
};

[[nodiscard]] AutomationTargetInfo describeTarget(const AutomationTarget& target, const MixerTrack& track);
[[nodiscard]] AutomationTargetInfo describeTarget(const AutomationTarget& target, const ReturnBus& bus);

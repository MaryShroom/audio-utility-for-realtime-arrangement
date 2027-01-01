#include "AutomationTarget.hpp"

#include "AudioClip.hpp"
#include "Mixer.hpp"
#include "effects/AudioEffect.hpp"
#include "effects/ClapEffect.hpp"

#include <charconv>
#include <cstring>

namespace {

// The track fader goes up to +12 dB, like a clip's gain.
constexpr float kGainMax = AudioClip::kMaxGain;

// Reads a whole non-negative number; false when there is anything else in the text.
bool parseUnsigned(std::string_view s, unsigned long long& out) {
    if (s.empty() || s.size() > 10) return false;
    const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return ec == std::errc{} && ptr == s.data() + s.size();
}

AutomationTarget unknown(std::string_view text) {
    AutomationTarget t;
    t.kind = AutomationTarget::Kind::Unknown;
    t.raw = std::string(text);
    return t;
}

}  // namespace

AutomationTarget AutomationTarget::simple(Kind kind) {
    AutomationTarget t;
    t.kind = kind;
    return t;
}

AutomationTarget AutomationTarget::sendLevel(int slot) {
    AutomationTarget t;
    t.kind = Kind::SendLevel;
    t.index = slot;
    return t;
}

AutomationTarget AutomationTarget::fxParam(int slot, std::string type, std::string name) {
    AutomationTarget t;
    t.kind = Kind::EffectParam;
    t.index = slot;
    t.effectType = std::move(type);
    t.paramName = std::move(name);
    return t;
}

AutomationTarget AutomationTarget::clapParam(int slot, std::string pluginId, std::uint32_t paramId) {
    AutomationTarget t;
    t.kind = Kind::ClapParam;
    t.index = slot;
    t.effectType = "clap";
    t.clapPluginId = std::move(pluginId);
    t.clapParamId = paramId;
    return t;
}

AutomationTarget AutomationTarget::withFxSlot(int slot) const {
    AutomationTarget t = *this;
    if (kind == Kind::EffectParam || kind == Kind::ClapParam) t.index = slot;
    return t;
}

AutomationTarget AutomationTarget::parse(std::string_view text) {
    // "track.gain" / "bus.gain": the same three knobs on either owner.
    for (const std::string_view owner : {std::string_view("track."), std::string_view("bus.")}) {
        if (text.substr(0, owner.size()) == owner) {
            const std::string_view rest = text.substr(owner.size());
            if (rest == "gain") return simple(Kind::Gain);
            if (rest == "pan") return simple(Kind::Pan);
            if (rest == "mute") return simple(Kind::Mute);
            return unknown(text);
        }
    }

    if (text == "midi.sustain") return simple(Kind::Sustain);
    if (text == "midi.bend") return simple(Kind::PitchBend);
    if (text == "midi.mod") return simple(Kind::ModWheel);

    if (text.substr(0, 5) == "send.") {   // send.<n>.level
        const std::string_view rest = text.substr(5);
        const std::size_t dot = rest.find('.');
        unsigned long long n = 0;
        if (dot == std::string_view::npos || rest.substr(dot) != ".level" || !parseUnsigned(rest.substr(0, dot), n) || n > 1000) {
            return unknown(text);
        }
        return sendLevel(static_cast<int>(n));
    }

    if (text.substr(0, 3) == "fx.") {   // fx.<slot>.<type>.<name>
        const std::string_view rest = text.substr(3);
        const std::size_t d1 = rest.find('.');
        if (d1 == std::string_view::npos) return unknown(text);
        const std::size_t d2 = rest.find('.', d1 + 1);
        if (d2 == std::string_view::npos) return unknown(text);
        unsigned long long slot = 0;
        if (!parseUnsigned(rest.substr(0, d1), slot) || slot > 1000) return unknown(text);
        const std::string_view type = rest.substr(d1 + 1, d2 - d1 - 1);
        const std::string_view name = rest.substr(d2 + 1);   // may contain dots or spaces
        if (type.empty() || name.empty()) return unknown(text);

        if (type == "clap") {   // fx.<slot>.clap.<plugin id>#<param id>   (the plugin id may be empty or contain dots)
            const std::size_t hash = name.rfind('#');
            unsigned long long id = 0;
            if (hash == std::string_view::npos || !parseUnsigned(name.substr(hash + 1), id) || id > 0xFFFFFFFFull) return unknown(text);
            return clapParam(static_cast<int>(slot), std::string(name.substr(0, hash)), static_cast<std::uint32_t>(id));
        }
        return fxParam(static_cast<int>(slot), std::string(type), std::string(name));
    }
    return unknown(text);
}

// Bus lanes are written as "track.*" too; parse() accepts either prefix.
std::string AutomationTarget::toString() const {
    switch (kind) {
        case Kind::Gain: return "track.gain";
        case Kind::Pan: return "track.pan";
        case Kind::Mute: return "track.mute";
        case Kind::Sustain: return "midi.sustain";
        case Kind::PitchBend: return "midi.bend";
        case Kind::ModWheel: return "midi.mod";
        case Kind::SendLevel: return "send." + std::to_string(index) + ".level";
        case Kind::EffectParam: return "fx." + std::to_string(index) + "." + effectType + "." + paramName;
        case Kind::ClapParam: return "fx." + std::to_string(index) + ".clap." + clapPluginId + "#" + std::to_string(clapParamId);
        case Kind::Unknown: break;
    }
    return raw;
}

namespace {

AutomationTargetInfo describeCommon(const AutomationTarget& t, const FxChain& fx, bool isBus,
                                    const SendSlot* sends, std::size_t sendCount) {
    using Kind = AutomationTarget::Kind;
    AutomationTargetInfo info;
    switch (t.kind) {
        case Kind::Gain:
            info = {true, false, 0.0f, kGainMax, 1.0f, "Gain"};
            return info;
        case Kind::Pan:
            info = {true, false, -1.0f, 1.0f, 0.0f, "Pan"};
            return info;
        case Kind::Mute:
            info = {true, true, 0.0f, 1.0f, 0.0f, "Mute"};
            return info;
        case Kind::Sustain:    // (a MIDI track's controls: describeTarget for a track says which tracks have them)
            info = {true, true, 0.0f, 1.0f, 0.0f, "Sustain pedal"};
            return info;
        case Kind::PitchBend:
            info = {true, false, -1.0f, 1.0f, 0.0f, "Pitch wheel"};
            return info;
        case Kind::ModWheel:
            info = {true, false, 0.0f, 1.0f, 0.0f, "Mod wheel"};
            return info;
        case Kind::SendLevel:
            (void)sends;
            if (isBus || t.index < 0 || static_cast<std::size_t>(t.index) >= sendCount) return info;
            info = {true, false, 0.0f, 1.0f, 0.0f, "Send " + std::to_string(t.index + 1) + " level"};
            return info;
        case Kind::EffectParam: {
            if (t.index < 0 || static_cast<std::size_t>(t.index) >= kMaxFxSlots) return info;
            const AudioEffect* e = fx.at(static_cast<std::size_t>(t.index));
            if (e == nullptr || t.effectType != e->typeKey()) return info;   // another effect sits there now
            for (std::size_t i = 0; i < e->paramCount(); ++i) {
                const EffectParamInfo p = e->paramInfo(i);
                if (t.paramName == p.name) {
                    info.valid = true;
                    info.toggle = p.kind == EffectParamInfo::Kind::Choice;
                    info.minValue = p.minValue;
                    info.maxValue = p.maxValue;
                    info.defaultValue = p.defaultValue;
                    info.label = std::string(e->typeName()) + ": " + p.name;
                    return info;
                }
            }
            return info;
        }
        case Kind::ClapParam: {
            if (t.index < 0 || static_cast<std::size_t>(t.index) >= kMaxFxSlots) return info;
            const AudioEffect* e = fx.at(static_cast<std::size_t>(t.index));
            if (e == nullptr || std::strcmp(e->typeKey(), "clap") != 0) return info;
            // (typeKey "clap" is only ever a ClapEffect)
            auto* ce = const_cast<ClapEffect*>(static_cast<const ClapEffect*>(e));   // params() builds its cache
            if (ce->isMissing() || (!t.clapPluginId.empty() && t.clapPluginId != ce->pluginId())) return info;
            const ClapParamInfo* p = ce->findParam(t.clapParamId);
            if (p == nullptr) return info;
            info.valid = true;
            info.toggle = p->stepped && (p->maxValue - p->minValue) <= 1.0;   // a switch; a longer list of choices is a plain lane (the plugin rounds)
            info.minValue = static_cast<float>(p->minValue);
            info.maxValue = static_cast<float>(p->maxValue);
            info.defaultValue = static_cast<float>(p->defaultValue);
            info.label = std::string(e->typeName()) + ": " + (p->module.empty() ? p->name : p->module + "/" + p->name);
            return info;
        }
        case Kind::Unknown:
            return info;
    }
    return info;
}

}  // namespace

AutomationTargetInfo describeTarget(const AutomationTarget& target, const MixerTrack& track) {
    using Kind = AutomationTarget::Kind;
    if ((target.kind == Kind::Sustain || target.kind == Kind::PitchBend || target.kind == Kind::ModWheel) && !track.isMidi()) {
        return AutomationTargetInfo{};   // an audio track has no pedal or wheels
    }
    return describeCommon(target, track.fx, false, track.sends.data(), track.sends.size());
}

AutomationTargetInfo describeTarget(const AutomationTarget& target, const ReturnBus& bus) {
    if (bus.isMaster) {   // the master fader has a gain and nothing else
        AutomationTargetInfo info;
        if (target.kind == AutomationTarget::Kind::Gain) info = {true, false, 0.0f, kMasterGainMax, 1.0f, "Gain"};
        return info;
    }
    using Kind = AutomationTarget::Kind;
    if (target.kind == Kind::Sustain || target.kind == Kind::PitchBend || target.kind == Kind::ModWheel) return AutomationTargetInfo{};
    return describeCommon(target, bus.fx, true, nullptr, 0);
}

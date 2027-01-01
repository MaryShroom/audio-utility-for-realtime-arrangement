#include "Mixer.hpp"

#include "AudioClip.hpp"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <numbers>
#include <utility>

namespace {
void updateAtomicMax(std::atomic<float>& target, float candidate) noexcept {
    float current = target.load(std::memory_order_relaxed);
    while (candidate > current &&
           !target.compare_exchange_weak(
               current,
               candidate,
               std::memory_order_release,
               std::memory_order_relaxed)) {
    }
}

void decayAtomic(std::atomic<float>& target, float factor) noexcept {
    const float clampedFactor = std::clamp(factor, 0.0f, 1.0f);
    float current = target.load(std::memory_order_acquire);
    while (true) {
        const float next = current * clampedFactor;
        if (target.compare_exchange_weak(
                current,
                next,
                std::memory_order_acq_rel,
                std::memory_order_acquire)) {
            break;
        }
    }
}
} // namespace

void PeakMeter::recordBlock(
    std::span<const float> leftSamples,
    std::span<const float> rightSamples
) noexcept {
    const std::size_t count = std::min(leftSamples.size(), rightSamples.size());
    float blockPeakL = 0.0f;
    float blockPeakR = 0.0f;

    for (std::size_t i = 0; i < count; ++i) {
        const float absL = std::fabs(leftSamples[i]);
        const float absR = std::fabs(rightSamples[i]);
        if (std::isfinite(absL) && absL > blockPeakL) blockPeakL = absL;

        if (std::isfinite(absR) && absR > blockPeakR) blockPeakR = absR;
    }

    updateAtomicMax(left, blockPeakL);
    updateAtomicMax(right, blockPeakR);
}

void PeakMeter::decay(float factor) noexcept {
    decayAtomic(left, factor);
    decayAtomic(right, factor);
}

void PeakMeter::reset() noexcept {
    left.store(0.0f, std::memory_order_release);
    right.store(0.0f, std::memory_order_release);
}

namespace {
struct PanGains {
    float left{0.70710678f};
    float right{0.70710678f};
};

[[nodiscard]] PanGains computeConstantPowerPan(float pan) noexcept {
    const float clampedPan = std::clamp(pan, -1.0f, 1.0f);
    const float normalized = (clampedPan + 1.0f) * 0.5f; // [0.0f, 1.0f]
    const float angle = normalized * (std::numbers::pi_v<float> * 0.5f); // [0, pi/2]
    return PanGains{
        .left = std::cos(angle),
        .right = std::sin(angle)
    };
}

[[nodiscard]] bool canRunClapPlugin(const ClapPluginInstance* plugin) noexcept {
    return plugin != nullptr && plugin->isValid() && plugin->isActive();
}
} // namespace

namespace {
// Plugin delay compensation: the most a track, bus or the direct sum is held back, in seconds. A chain
// that is later than this is not fully compensated.
constexpr double kMaxCompensationSeconds = 0.75;

void runCompensation(SampleDelayLine& line, std::size_t want, bool& hot, std::span<float> left,
                     std::span<float> right) noexcept {
    line.processDelayed(want, hot, left, right);
}

// A skipped track or bus (muted, silent, removed) does not feed its delay line: forget what it holds.
void settleCompensation(SampleDelayLine& line, bool& hot) noexcept { line.forget(hot); }

[[nodiscard]] std::uint32_t pluginLatency(const ClapPluginInstance* plugin) noexcept {
    return (plugin && plugin->isValid()) ? plugin->getReportedLatencySamples() : 0u;
}
} // namespace

std::uint32_t Mixer::trackLatencySamples(std::size_t index) const {
    if (index >= trackCount()) return 0;
    const MixerTrack& t = trackAt(index);
    return t.fx.latencySamples() + pluginLatency(t.getClapPlugin());
}

std::uint32_t Mixer::busLatencySamples(std::size_t index) const {
    if (index >= kMaxReturnBuses) return 0;
    const ReturnBus& b = returnBusAt(index);
    return b.fx.latencySamples() + pluginLatency(b.getClapPlugin());
}

void Mixer::updateAllLatencies() {
    for (std::size_t i = 0; i < trackCount(); ++i) {
        MixerTrack& t = trackAt(i);
        if (!t.isRemoved()) t.fx.updateLatency();
    }
    for (std::size_t i = 0; i < kMaxReturnBuses; ++i) returnBusAt(i).fx.updateLatency();
}

std::size_t Mixer::compensationCapacity() const noexcept {
    return static_cast<std::size_t>(sampleRate_ * kMaxCompensationSeconds);
}

void Mixer::planCompensation(std::size_t trackCount, std::size_t busCount, CompensationPlan& plan) const noexcept {
    // Counts the built-in FX chains only, not the per-track / per-bus ClapPluginInstance (nothing in src/ sets one).
    plan = CompensationPlan{};
    std::array<std::uint32_t, kMaxTracks> trackLatency{};
    std::array<std::uint32_t, kMaxReturnBuses> busLatency{};
    std::uint32_t slowestTrack = 0;
    std::uint32_t slowestBus = 0;
    for (std::size_t ti = 0; ti < trackCount && ti < kMaxTracks; ++ti) {
        if (!tracks_[ti] || tracks_[ti]->isRemoved()) continue;
        trackLatency[ti] = tracks_[ti]->fx.latencySamples();
        slowestTrack = std::max(slowestTrack, trackLatency[ti]);
    }
    for (std::size_t bi = 0; bi < busCount && bi < kMaxReturnBuses; ++bi) {
        busLatency[bi] = returnBuses_[bi].fx.latencySamples();
        slowestBus = std::max(slowestBus, busLatency[bi]);
    }
    for (std::size_t ti = 0; ti < trackCount && ti < kMaxTracks; ++ti) plan.track[ti] = slowestTrack - trackLatency[ti];
    for (std::size_t bi = 0; bi < busCount && bi < kMaxReturnBuses; ++bi) plan.bus[bi] = slowestBus - busLatency[bi];
    plan.slowestTrack = slowestTrack;
    plan.direct = slowestBus;
    const std::uint64_t total = static_cast<std::uint64_t>(slowestTrack) + slowestBus;
    plan.total = static_cast<std::uint32_t>(std::min<std::uint64_t>(total, 0xFFFFFFFFu));
}

void Mixer::restartAutomation() noexcept {
    for (std::size_t i = 0; i < trackCount_.load(std::memory_order_acquire) && i < kMaxTracks; ++i) {
        if (tracks_[i]) tracks_[i]->automation.restart();
    }
    for (ReturnBus& bus : returnBuses_) bus.automation.restart();
    master_.automation.restart();
    // What a plugin's own window changed before this play is not a hand on a lane's knob (see applyAutomation).
    for (std::size_t i = 0; i < trackCount_.load(std::memory_order_acquire) && i < kMaxTracks; ++i) {
        if (tracks_[i]) tracks_[i]->fx.clearClapMoves();
    }
    for (ReturnBus& bus : returnBuses_) bus.fx.clearClapMoves();
    // The Auto button starts looking at the knobs afresh.
    for (std::size_t i = 0; i < trackCount_.load(std::memory_order_acquire) && i < kMaxTracks; ++i) {
        if (tracks_[i]) tracks_[i]->watch.reset();
    }
    for (ReturnBus& bus : returnBuses_) bus.watch.reset();
    master_.watch.reset();
}

void Mixer::applyAutomation(std::size_t startFrame, std::size_t numFrames, std::size_t trackCount, std::size_t busCount,
                            const CompensationPlan& plan) noexcept {
    if (midiTransport_ == nullptr) return;   // the tempo comes from there
    const double bpm = midiTransport_->bpm();
    if (!(bpm > 0.0)) return;
    const double framesPerBeat = sampleRate_ * 60.0 / bpm;

    // A knob is read for the sound it works on. With plugin delay compensation that sound left its clip a
    // while ago, so the lane is read that many samples before the playhead (not before the song start).
    const auto valueAt = [&](const AutomationLane& lane, std::uint32_t delay) noexcept {
        const std::size_t frame = startFrame > delay ? startFrame - delay : 0;
        const float v = lane.valueAtFrame(frame, framesPerBeat);
        return std::isfinite(v) ? v : lane.defaultValue();
    };
    using Kind = AutomationTarget::Kind;
    using State = AutomationRig::State;
    const float gainMax = AudioClip::kMaxGain;

    // Moves one knob. `current` is the knob's value now; `write` sets the new value and returns what the knob
    // has afterwards (it may clamp). Touch detection: if the knob is not what the lane wrote last time,
    // somebody moved it by hand, and the lane leaves it alone until playback starts again.
    // True when the knob is in the hand's care (this block or earlier): then `current` is what the hand set.
    const auto drive = [](State& st, float current, auto&& write) noexcept {
        if (st.overridden) return true;
        if (st.written && current != st.last) { st.overridden = true; return true; }
        st.last = write();
        st.written = true;
        return false;
    };
    // A knob of an armed lane that the hand has: hands its value to the UI thread, at the song position the lane
    // would have been read at (the same shift as `valueAt`).
    // In Touch mode, once the mouse button is up the lane takes the knob back (and nothing more is recorded).
    const bool hand = handDown_.load(std::memory_order_relaxed);
    const auto record = [&](std::uint16_t owner, const AutomationRig::Entry& e, State& st, float value, std::uint32_t delay) noexcept {
        if (!e.lane.armed() || !std::isfinite(value)) return;
        if (e.lane.recordMode() == AutomationRecordMode::Touch && !hand) {
            st = State{};
            // Tells the recorder the take is over (a NaN value), so a later touch does not join onto it.
            takeRing_.push(AutomationTakeSample{e.lane.id(), owner, std::nanf(""), 0.0});
            return;
        }
        const std::size_t frame = startFrame > delay ? startFrame - delay : 0;
        takeRing_.push(AutomationTakeSample{e.lane.id(), owner, value, static_cast<double>(frame) / framesPerBeat});
    };

    // A CLAP effect's parameter: the lane sends the plugin its values for this block (one every 32 frames where
    // the value changed, so a ramp is a fine staircase). If the plugin reports that its own window moved the
    // parameter to something the lane did not write, that is a hand: the lane lets go (and records, if armed).
    // `delay` is how long the sound has been on its way to the effect, as for the built-in effects.
    const auto clapLane = [&](FxChain& fx, std::uint16_t owner, const AutomationRig::Entry& e, State& st, std::uint32_t delay) noexcept {
        if (e.target.index < 0 || static_cast<std::size_t>(e.target.index) >= kMaxFxSlots) return;
        const auto slot = static_cast<std::size_t>(e.target.index);
        double moved = 0.0;
        if (fx.clapMove(slot, e.target.clapPluginId, e.target.clapParamId, moved) && std::isfinite(moved)) {
            const float m = static_cast<float>(moved);
            if (st.overridden) {
                st.last = m;
            } else if (!st.written || std::fabs(m - st.last) > 1e-5f * (1.0f + std::fabs(st.last))) {   // (not just the plugin repeating our value)
                st.overridden = true;
                st.last = m;
            }
        }
        if (e.lane.recordMode() == AutomationRecordMode::Write && !st.written) {
            // W on a plugin knob: the plugin's value cannot be read, so the lane's own value is where the take starts.
            st.written = true;
            st.last = e.lane.valueAtFrame(startFrame > delay ? startFrame - delay : 0, framesPerBeat);
            if (!std::isfinite(st.last)) st.last = e.lane.defaultValue();
        }
        if (st.overridden) {
            record(owner, e, st, st.last, delay);
            return;
        }
        constexpr std::size_t kStep = 32;
        for (std::size_t o = 0; o < numFrames; o += kStep) {
            const std::size_t at = startFrame + o;
            const float v = [&] {
                const float x = e.lane.valueAtFrame(at > delay ? at - delay : 0, framesPerBeat);
                return std::isfinite(x) ? x : e.lane.defaultValue();
            }();
            if (st.written && v == st.last) continue;
            // No such effect, bypassed, or the plugin's event list is full: try again next block.
            if (!fx.queueClapParam(slot, e.target.clapPluginId, e.target.clapParamId, v, static_cast<std::uint32_t>(o))) return;
            st.last = v;
            st.written = true;
        }
    };

    // The Auto button: a knob that no lane drives, moved by hand while the song plays, is reported (like an armed
    // lane's knob, from the first move until playback stops). The recorder makes a lane for it afterwards.
    // `delays` are how late the sound is at gain, pan, mute and the sends, and at slot 0 of the effects.
    struct WatchDelays {
        std::uint32_t gain{0}, pan{0}, mute{0}, send{0}, fx{0};
    };
    const bool autoRec = autoRecord_.load(std::memory_order_relaxed);
    const auto watchOwner = [&](KnobWatch& w, AutomationRig& rig, FxChain& fx, std::uint16_t owner, bool isBus, float gain, float pan,
                                bool mute, const std::array<SendSlot, kMaxSendsPerTrack>* sends, const WatchDelays& d,
                                const float* midiNow) noexcept {   // midiNow: pedal, pitch wheel, mod wheel of a MIDI track (else nullptr)
        using Kd = AutomationTarget::Kind;
        // Which knobs a lane already drives.
        std::bitset<KnobWatch::kCount> driven;
        struct DrivenClap {
            std::uint8_t slot{0};
            std::uint32_t id{0};
        };
        std::array<DrivenClap, 16> drivenClap{};
        std::size_t drivenClapCount = 0;
        const auto fxIndex = [](std::size_t slot, std::size_t i) { return 3 + kMaxSendsPerTrack + slot * KnobWatch::kFxKnobs + i; };
        rig.forEach([&](const AutomationRig::Entry& e, State&) noexcept {
            switch (e.target.kind) {
                case Kd::Gain: driven.set(0); break;
                case Kd::Pan: driven.set(1); break;
                case Kd::Mute: driven.set(2); break;
                case Kd::SendLevel:
                    if (e.target.index >= 0 && static_cast<std::size_t>(e.target.index) < kMaxSendsPerTrack)
                        driven.set(3 + static_cast<std::size_t>(e.target.index));
                    break;
                case Kd::EffectParam:
                    if (e.target.index >= 0) {
                        const int i = fx.paramIndexOf(static_cast<std::size_t>(e.target.index), e.target.effectType.c_str(), e.target.paramName.c_str());
                        if (i >= 0 && static_cast<std::size_t>(i) < KnobWatch::kFxKnobs) driven.set(fxIndex(static_cast<std::size_t>(e.target.index), static_cast<std::size_t>(i)));
                    }
                    break;
                case Kd::ClapParam:
                    if (e.target.index >= 0 && drivenClapCount < drivenClap.size())
                        drivenClap[drivenClapCount++] = DrivenClap{static_cast<std::uint8_t>(e.target.index), e.target.clapParamId};
                    break;
                case Kd::Sustain: driven.set(KnobWatch::kMidiBase); break;
                case Kd::PitchBend: driven.set(KnobWatch::kMidiBase + 1); break;
                case Kd::ModWheel: driven.set(KnobWatch::kMidiBase + 2); break;
                case Kd::Unknown: break;
            }
        });
        const auto beatAt = [&](std::uint32_t delay) noexcept {
            return static_cast<double>(startFrame > delay ? startFrame - delay : 0) / framesPerBeat;
        };
        const auto push = [&](Kd kind, std::size_t slot, std::size_t param, std::uint32_t clapId, float value, double beat) noexcept {
            takeRing_.push(AutomationTakeSample{0, owner, value, beat, static_cast<std::uint8_t>(kind), static_cast<std::uint8_t>(slot),
                                                static_cast<std::uint16_t>(param), clapId});
        };
        const auto look = [&](std::size_t k, float now, Kd kind, std::size_t slot, std::size_t param, std::uint32_t delay) noexcept {
            if (driven.test(k)) { w.state[k] = 1; w.value[k] = now; return; }
            const double beat = beatAt(delay);
            if (w.state[k] == 0) { w.state[k] = 1; w.value[k] = now; return; }
            if (w.state[k] == 1) {
                if (now == w.value[k]) return;
                // The value before the move first (a frame earlier), so the lane holds it up to the move.
                push(kind, slot, param, 0, w.value[k], beat - 1.0 / framesPerBeat);
                w.state[k] = 2;
            }
            w.value[k] = now;
            push(kind, slot, param, 0, now, beat);
        };
        look(0, gain, Kd::Gain, 0, 0, d.gain);
        look(1, pan, Kd::Pan, 0, 0, d.pan);
        look(2, mute ? 1.0f : 0.0f, Kd::Mute, 0, 0, d.mute);
        if (sends != nullptr) {
            for (std::size_t s = 0; s < kMaxSendsPerTrack; ++s) look(3 + s, (*sends)[s].level.load(std::memory_order_acquire), Kd::SendLevel, s, 0, d.send);
        }
        if (midiNow != nullptr) {
            look(KnobWatch::kMidiBase, midiNow[0], Kd::Sustain, 0, 0, d.mute);   // (they work on the synth, at the track's input)
            look(KnobWatch::kMidiBase + 1, midiNow[1], Kd::PitchBend, 0, 0, d.mute);
            look(KnobWatch::kMidiBase + 2, midiNow[2], Kd::ModWheel, 0, 0, d.mute);
        }
        for (std::size_t slot = 0; slot < kMaxFxSlots; ++slot) {
            const std::size_t n = std::min(fx.paramCountAt(slot), KnobWatch::kFxKnobs);
            for (std::size_t i = 0; i < KnobWatch::kFxKnobs; ++i) {
                float v = 0.0f;
                if (i >= n || !fx.readParamIndex(slot, i, v)) { w.state[fxIndex(slot, i)] = 0; continue; }   // (no effect there: nothing to compare)
                look(fxIndex(slot, i), v, Kd::EffectParam, slot, i, d.fx + fx.latencyBeforeSlot(slot));
            }
            // A CLAP effect says by itself which parameters its own window moved.
            std::array<FxChain::ClapMove, 16> moves{};
            const std::size_t mc = fx.copyClapMoves(slot, moves.data(), moves.size());
            for (std::size_t j = 0; j < mc; ++j) {
                bool isDriven = false;
                for (std::size_t q = 0; q < drivenClapCount; ++q) isDriven = isDriven || (drivenClap[q].slot == slot && drivenClap[q].id == moves[j].id);
                if (isDriven || !std::isfinite(moves[j].value)) continue;
                std::size_t at = w.clapCount;
                for (std::size_t q = 0; q < w.clapCount; ++q) {
                    if (w.clap[q].slot == slot && w.clap[q].id == moves[j].id) { at = q; break; }
                }
                if (at == w.clapCount) {
                    if (w.clapCount >= KnobWatch::kClapTouched) continue;
                    w.clap[w.clapCount++] = KnobWatch::ClapTouched{static_cast<std::uint8_t>(slot), moves[j].id, 0.0f};
                }
                w.clap[at].value = static_cast<float>(moves[j].value);
            }
        }
        for (std::size_t q = 0; q < w.clapCount; ++q) {   // (held until playback stops, like a latched lane)
            const std::size_t slot = w.clap[q].slot;
            bool isDriven = false;
            for (std::size_t r = 0; r < drivenClapCount; ++r) isDriven = isDriven || (drivenClap[r].slot == slot && drivenClap[r].id == w.clap[q].id);
            if (!isDriven) push(Kd::ClapParam, slot, 0, w.clap[q].id, w.clap[q].value, beatAt(d.fx + fx.latencyBeforeSlot(slot)));
        }
        (void)isBus;
    };

    for (std::size_t ti = 0; ti < trackCount && ti < kMaxTracks; ++ti) {
        MixerTrack* t = tracks_[ti].get();
        if (t == nullptr || t->isRemoved()) continue;
        const auto owner = static_cast<std::uint16_t>(ti);
        // The fader, the pan and the sends come after the track's effects and its hold-back: the sound is
        // plan.slowestTrack late there. Mute works on the track's input.
        t->automation.forEach([&](const AutomationRig::Entry& e, State& st) noexcept {
            if (e.lane.recordMode() == AutomationRecordMode::Write) st.overridden = true;   // (W: the hand has the knob from the start)
            switch (e.target.kind) {
                case Kind::Gain:
                    if (drive(st, t->getGain(), [&] { t->setGain(std::clamp(valueAt(e.lane, plan.slowestTrack), 0.0f, gainMax)); return t->getGain(); }))
                        record(owner, e, st, t->getGain(), plan.slowestTrack);
                    break;
                case Kind::Pan:
                    if (drive(st, t->getPan(), [&] { t->setPan(valueAt(e.lane, plan.slowestTrack)); return t->getPan(); }))
                        record(owner, e, st, t->getPan(), plan.slowestTrack);
                    break;
                case Kind::Mute:
                    if (drive(st, t->isMuted() ? 1.0f : 0.0f, [&] { t->setMute(valueAt(e.lane, 0) >= 0.5f); return t->isMuted() ? 1.0f : 0.0f; }))
                        record(owner, e, st, t->isMuted() ? 1.0f : 0.0f, 0);
                    break;
                case Kind::Sustain:    // a MIDI track's pedal and wheels: values the synth reads at the start of its block
                case Kind::PitchBend:
                case Kind::ModWheel:
                    if (t->isMidi()) {
                        const auto which = e.target.kind == Kind::Sustain ? MidiTrack::MidiControl::Sustain
                                         : e.target.kind == Kind::PitchBend ? MidiTrack::MidiControl::PitchBend
                                                                            : MidiTrack::MidiControl::ModWheel;
                        std::atomic<float>& ctl = t->midi->control(which);
                        const float lo = which == MidiTrack::MidiControl::PitchBend ? -1.0f : 0.0f;
                        if (drive(st, ctl.load(std::memory_order_acquire), [&] {
                                float v = std::clamp(valueAt(e.lane, 0), lo, 1.0f);
                                if (which == MidiTrack::MidiControl::Sustain) v = v >= 0.5f ? 1.0f : 0.0f;
                                ctl.store(v, std::memory_order_release);
                                return ctl.load(std::memory_order_acquire);
                            }))
                            record(owner, e, st, ctl.load(std::memory_order_acquire), 0);
                    }
                    break;
                case Kind::SendLevel:
                    if (e.target.index >= 0 && static_cast<std::size_t>(e.target.index) < kMaxSendsPerTrack) {
                        auto& level = t->sends[static_cast<std::size_t>(e.target.index)].level;
                        if (drive(st, level.load(std::memory_order_acquire), [&] {
                                level.store(std::clamp(valueAt(e.lane, plan.slowestTrack), 0.0f, 1.0f), std::memory_order_release);
                                return level.load(std::memory_order_acquire);
                            }))
                            record(owner, e, st, level.load(std::memory_order_acquire), plan.slowestTrack);
                    }
                    break;
                case Kind::EffectParam:
                    if (e.target.index >= 0) {
                        const auto slot = static_cast<std::size_t>(e.target.index);
                        float now = 0.0f;
                        if (!t->fx.readParam(slot, e.target.effectType.c_str(), e.target.paramName.c_str(), now)) break;
                        if (drive(st, now, [&] {
                                float applied = now;
                                t->fx.automateParam(slot, e.target.effectType.c_str(), e.target.paramName.c_str(),
                                                    valueAt(e.lane, t->fx.latencyBeforeSlot(slot)), &applied);
                                return applied;
                            }))
                            record(owner, e, st, now, t->fx.latencyBeforeSlot(slot));
                    }
                    break;
                case Kind::ClapParam:
                    if (e.target.index >= 0) clapLane(t->fx, owner, e, st, t->fx.latencyBeforeSlot(static_cast<std::size_t>(e.target.index)));
                    break;
                case Kind::Unknown: break;
            }
        });
        if (autoRec) {
            const float midiNow[3] = {t->isMidi() ? t->midi->control(MidiTrack::MidiControl::Sustain).load(std::memory_order_acquire) : 0.0f,
                                      t->isMidi() ? t->midi->control(MidiTrack::MidiControl::PitchBend).load(std::memory_order_acquire) : 0.0f,
                                      t->isMidi() ? t->midi->control(MidiTrack::MidiControl::ModWheel).load(std::memory_order_acquire) : 0.0f};
            watchOwner(t->watch, t->automation, t->fx, owner, false, t->getGain(), t->getPan(), t->isMuted(), &t->sends,
                       WatchDelays{plan.slowestTrack, plan.slowestTrack, 0, plan.slowestTrack, 0}, t->isMidi() ? midiNow : nullptr);
        }
        t->fx.clearClapMoves();   // (every lane has looked at them)
    }

    for (std::size_t bi = 0; bi < busCount && bi < kMaxReturnBuses; ++bi) {
        ReturnBus& bus = returnBuses_[bi];
        const auto owner = static_cast<std::uint16_t>(AutomationTakeSample::kBusFlag | bi);
        // A bus gets its sound after the tracks' hold-back; its fader and pan come after its own effects.
        bus.automation.forEach([&](const AutomationRig::Entry& e, State& st) noexcept {
            if (e.lane.recordMode() == AutomationRecordMode::Write) st.overridden = true;
            switch (e.target.kind) {
                case Kind::Gain:
                    if (drive(st, bus.getGain(), [&] { bus.setGain(std::clamp(valueAt(e.lane, plan.total), 0.0f, gainMax)); return bus.getGain(); }))
                        record(owner, e, st, bus.getGain(), plan.total);
                    break;
                case Kind::Pan:
                    if (drive(st, bus.getPan(), [&] { bus.setPan(valueAt(e.lane, plan.total)); return bus.getPan(); }))
                        record(owner, e, st, bus.getPan(), plan.total);
                    break;
                case Kind::Mute:
                    if (drive(st, bus.isMuted() ? 1.0f : 0.0f, [&] { bus.setMute(valueAt(e.lane, plan.slowestTrack) >= 0.5f); return bus.isMuted() ? 1.0f : 0.0f; }))
                        record(owner, e, st, bus.isMuted() ? 1.0f : 0.0f, plan.slowestTrack);
                    break;
                case Kind::EffectParam:
                    if (e.target.index >= 0) {
                        const auto slot = static_cast<std::size_t>(e.target.index);
                        float now = 0.0f;
                        if (!bus.fx.readParam(slot, e.target.effectType.c_str(), e.target.paramName.c_str(), now)) break;
                        if (drive(st, now, [&] {
                                float applied = now;
                                bus.fx.automateParam(slot, e.target.effectType.c_str(), e.target.paramName.c_str(),
                                                     valueAt(e.lane, plan.slowestTrack + bus.fx.latencyBeforeSlot(slot)), &applied);
                                return applied;
                            }))
                            record(owner, e, st, now, plan.slowestTrack + bus.fx.latencyBeforeSlot(slot));
                    }
                    break;
                case Kind::ClapParam:
                    if (e.target.index >= 0)
                        clapLane(bus.fx, owner, e, st, plan.slowestTrack + bus.fx.latencyBeforeSlot(static_cast<std::size_t>(e.target.index)));
                    break;
                case Kind::SendLevel:   // buses have no sends
                case Kind::Sustain: case Kind::PitchBend: case Kind::ModWheel:   // (nor a pedal or wheels)
                case Kind::Unknown: break;
            }
        });
        if (autoRec) {
            watchOwner(bus.watch, bus.automation, bus.fx, owner, true, bus.getGain(), bus.getPan(), bus.isMuted(), nullptr,
                       WatchDelays{plan.total, plan.total, plan.slowestTrack, 0, plan.slowestTrack}, nullptr);
        }
        bus.fx.clearClapMoves();
    }

    // The master fader: its lane (gain only) moves the engine's master gain, read at the very end of the mix.
    if (std::atomic<float>* const gainRef = masterGainRef_.load(std::memory_order_acquire); gainRef != nullptr) {
        const auto owner = static_cast<std::uint16_t>(AutomationTakeSample::kBusFlag | kMaxReturnBuses);
        const auto now = [&]() noexcept { return gainRef->load(std::memory_order_acquire); };
        master_.automation.forEach([&](const AutomationRig::Entry& e, State& st) noexcept {
            if (e.lane.recordMode() == AutomationRecordMode::Write) st.overridden = true;
            if (e.target.kind != Kind::Gain) return;
            if (drive(st, now(), [&] {
                    gainRef->store(std::clamp(valueAt(e.lane, plan.total), 0.0f, kMasterGainMax), std::memory_order_release);
                    return now();
                }))
                record(owner, e, st, now(), plan.total);
        });
        if (autoRec) {
            watchOwner(master_.watch, master_.automation, master_.fx, owner, true, now(), 0.0f, false, nullptr,
                       WatchDelays{plan.total, plan.total, plan.total, 0, 0}, nullptr);
        }
    }
}

std::uint32_t Mixer::totalLatencySamples() const noexcept {
    const std::size_t busCount = std::min(returnBusesInUse_.load(std::memory_order_acquire), returnBuses_.size());
    CompensationPlan plan;
    planCompensation(trackCount_.load(std::memory_order_acquire), busCount, plan);
    return plan.total;
}

void Mixer::prepare(std::size_t maxFrames, double sampleRate) {
    scratchLeft_.assign(maxFrames, 0.0f);
    scratchRight_.assign(maxFrames, 0.0f);
    scratchMono_.assign(maxFrames, 0.0f);
    for (std::size_t i = 0; i < kMaxTracks; ++i) {
        sidechainL_[i].assign(maxFrames, 0.0f);
        sidechainR_[i].assign(maxFrames, 0.0f);
    }
    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 48000.0;
    maxFrames_ = maxFrames;
    directLeft_.assign(maxFrames, 0.0f);
    directRight_.assign(maxFrames, 0.0f);
    directDelay_.prepare(compensationCapacity());
    directDelayHot_ = false;

    const std::size_t count = trackCount_.load(std::memory_order_relaxed);
    for (std::size_t i = 0; i < count; ++i) {
        if (!tracks_[i]) continue;
        if (tracks_[i]->isMidi()) tracks_[i]->midi->prepare(sampleRate_);
        tracks_[i]->fx.prepare(sampleRate_, maxFrames_);
        tracks_[i]->compDelay.prepare(compensationCapacity());
        tracks_[i]->compDelayHot = false;
    }

    for (auto& bus : returnBuses_) {
        bus.accumLeft.assign(maxFrames, 0.0f);
        bus.accumRight.assign(maxFrames, 0.0f);
        bus.fx.prepare(sampleRate_, maxFrames_);
        bus.compDelay.prepare(compensationCapacity());
        bus.compDelayHot = false;
    }
}

void Mixer::setBlockContext(
    std::span<const MidiEvent> midiEvents,
    const Transport* transport,
    std::size_t transportBlockStartFrame,
    std::int64_t steadyTimeSamples
) noexcept {
    blockMidiEvents_ = midiEvents;
    blockTransport_ = transport;
    blockTransportStartFrame_ = transportBlockStartFrame;
    blockSteadyTimeSamples_ = steadyTimeSamples;
}

void Mixer::clearBlockContext() noexcept {
    blockMidiEvents_ = {};
    blockTransport_ = nullptr;
    blockTransportStartFrame_ = 0;
    blockSteadyTimeSamples_ = 0;
}

MixerTrack& Mixer::addTrack(std::string name) {
    const std::size_t index = trackCount_.load(std::memory_order_relaxed);   // single writer
    if (index >= kMaxTracks) throw std::length_error("Mixer: track limit reached");

    auto track = std::make_unique<MixerTrack>(std::move(name));
    track->fx.configure(sampleRate_, maxFrames_);
    track->compDelay.prepare(compensationCapacity());
    tracks_[index] = std::move(track);                                        // build it completely first
    trackCount_.store(index + 1, std::memory_order_release);                  // then publish
    return *tracks_[index];
}

MixerTrack& Mixer::addMidiTrack(std::string name) {
    const std::size_t index = trackCount_.load(std::memory_order_relaxed);   // single writer
    if (index >= kMaxTracks) throw std::length_error("Mixer: track limit reached");

    auto track = std::make_unique<MixerTrack>(std::move(name));
    track->kind = TrackKind::Midi;
    track->midi = std::make_unique<MidiTrack>(sampleRate_);
    track->fx.configure(sampleRate_, maxFrames_);
    track->compDelay.prepare(compensationCapacity());
    tracks_[index] = std::move(track);                                        // build it completely first
    trackCount_.store(index + 1, std::memory_order_release);                  // then publish
    return *tracks_[index];
}

MixerTrack& Mixer::duplicateTrack(std::size_t index, const std::string& nameSuffix) {
    const std::size_t count = trackCount_.load(std::memory_order_relaxed);   // single writer
    if (index >= count || !tracks_[index] || tracks_[index]->isRemoved()) {
        throw std::out_of_range("Mixer::duplicateTrack");
    }
    if (count >= kMaxTracks) throw std::length_error("Mixer: track limit reached");

    const MixerTrack& src = *tracks_[index];
    auto copy = std::make_unique<MixerTrack>(src.track->name() + nameSuffix);
    copy->kind = src.kind;
    copy->colour = src.colour;
    copy->collapsed = src.collapsed;
    copy->laneHeight = src.laneHeight;
    copy->input = src.input;
    if (src.isMidi()) {
        copy->midi = std::make_unique<MidiTrack>(sampleRate_);
        copy->midi->setInstances(src.midi->instances());
        copy->midi->setSynthSettings(src.midi->synthSettings());
    }
    copy->track->setClips(src.track->clips());
    copy->setGain(src.getGain());
    copy->setPan(src.getPan());
    copy->setMute(src.isMuted());
    copy->fx.configure(sampleRate_, maxFrames_);
    copy->compDelay.prepare(compensationCapacity());
    copy->fx.copyFrom(src.fx);   // same effects, same settings (separate instances)
    copy->automation.publish(src.automation.lanesCopy());   // and the same automation
    copy->sendSlots = src.sendSlots;
    for (std::size_t i = 0; i < kMaxSendsPerTrack; ++i) {
        const SendSlot& from = src.sends[i];
        copy->sends[i].configure(from.busIndex.load(std::memory_order_acquire),
                                 from.level.load(std::memory_order_acquire),
                                 from.enabled.load(std::memory_order_acquire),
                                 from.preFader.load(std::memory_order_acquire));
    }

    tracks_[count] = std::move(copy);
    trackCount_.store(count + 1, std::memory_order_release);   // publish
    return *tracks_[count];
}

std::unique_ptr<MixerTrack> Mixer::detachLastTrack() {
    const std::size_t count = trackCount_.load(std::memory_order_relaxed);   // single writer
    if (count == 0) return nullptr;
    trackCount_.store(count - 1, std::memory_order_release);
    return std::move(tracks_[count - 1]);
}

MixerTrack& Mixer::attachTrack(std::unique_ptr<MixerTrack> track) {
    const std::size_t index = trackCount_.load(std::memory_order_relaxed);   // single writer
    if (index >= kMaxTracks) throw std::length_error("Mixer: track limit reached");
    if (!track) throw std::invalid_argument("Mixer::attachTrack");
    track->meter.reset();                                                    // no stale level from before
    if (track->compDelay.maxDelaySamples() == 0) track->compDelay.prepare(compensationCapacity());
    track->compDelayHot = false;
    tracks_[index] = std::move(track);
    trackCount_.store(index + 1, std::memory_order_release);                  // then publish
    return *tracks_[index];
}

void Mixer::resetEffects() noexcept {
    const std::size_t count = trackCount_.load(std::memory_order_acquire);
    for (std::size_t ti = 0; ti < count; ++ti) {
        if (!tracks_[ti]) continue;
        tracks_[ti]->fx.reset();
        settleCompensation(tracks_[ti]->compDelay, tracks_[ti]->compDelayHot);
    }
    for (auto& bus : returnBuses_) {
        bus.fx.reset();
        settleCompensation(bus.compDelay, bus.compDelayHot);
    }
    settleCompensation(directDelay_, directDelayHot_);
}

bool Mixer::hasEffects() const noexcept {
    const std::size_t count = trackCount_.load(std::memory_order_acquire);
    for (std::size_t ti = 0; ti < count; ++ti) {
        if (tracks_[ti] && tracks_[ti]->fx.active()) return true;
    }
    const std::size_t buses = std::min(returnBusesInUse_.load(std::memory_order_acquire), returnBuses_.size());
    for (std::size_t bi = 0; bi < buses; ++bi) {
        if (returnBuses_[bi].fx.active()) return true;
    }
    return false;
}

void Mixer::decayMeters(float factor) noexcept {
    const std::size_t count = trackCount_.load(std::memory_order_acquire);
    for (std::size_t ti = 0; ti < count; ++ti) {
        if (tracks_[ti]) tracks_[ti]->meter.decay(factor);
    }
    for (auto& bus : returnBuses_) bus.meter.decay(factor);
}

bool Mixer::liveMidiBusy() const noexcept {
    const std::size_t count = trackCount_.load(std::memory_order_acquire);
    for (std::size_t ti = 0; ti < count; ++ti) {
        const auto& t = tracks_[ti];
        if (t && t->isMidi() && t->midi->liveBusy()) return true;
    }
    return false;
}

void Mixer::silenceMidiTracks() noexcept {
    const std::size_t count = trackCount_.load(std::memory_order_acquire);
    for (std::size_t ti = 0; ti < count; ++ti) {
        const auto& t = tracks_[ti];
        if (t && t->isMidi()) t->midi->silence();
    }
}

bool Mixer::sidechainWouldLoop(std::size_t dest, std::size_t source) const noexcept {
    const std::size_t count = trackCount_.load(std::memory_order_acquire);
    if (dest >= count || source >= count) return false;
    // Walk from the source through what its effects listen to; reaching `dest` closes a loop.
    std::array<bool, kMaxTracks> seen{};
    std::array<std::size_t, kMaxTracks> stack{};
    std::size_t top = 0;
    stack[top++] = source;
    seen[source] = true;
    while (top > 0) {
        const std::size_t t = stack[--top];
        if (t == dest) return true;
        if (!tracks_[t]) continue;
        for (std::size_t slot = 0; slot < kMaxFxSlots; ++slot) {
            const AudioEffect* e = tracks_[t]->fx.at(slot);
            if (e == nullptr || !e->hasSidechainInput()) continue;
            const int s = e->sidechainSource();
            if (s < 0 || static_cast<std::size_t>(s) >= count || seen[static_cast<std::size_t>(s)]) continue;
            seen[static_cast<std::size_t>(s)] = true;
            stack[top++] = static_cast<std::size_t>(s);
        }
    }
    return false;
}

bool Mixer::removeTrack(std::size_t index) noexcept {
    const std::size_t count = trackCount_.load(std::memory_order_acquire);
    if (index >= count || !tracks_[index]) return false;
    tracks_[index]->markRemoved();
    return true;
}

void Mixer::purgeRemovedTracks() {
    const std::size_t count = trackCount_.load(std::memory_order_acquire);
    std::size_t writeIdx = 0;
    std::array<bool, kMaxTracks> survivor{};

    for (std::size_t readIdx = 0; readIdx < count; ++readIdx) {
        auto& entry = tracks_[readIdx];
        survivor[readIdx] = entry && !entry->isRemoved();
        if (!entry || entry->isRemoved()) {
            entry.reset(); // Frees AudioTrack & MixerTrack memory while stopped
            continue;
        }
        if (writeIdx != readIdx) {
            tracks_[writeIdx] = std::move(entry);
        }
        ++writeIdx;
    }

    for (std::size_t i = writeIdx; i < count; ++i) {
        tracks_[i].reset();
    }

    trackCount_.store(writeIdx, std::memory_order_release);

    // The tracks moved up: what the effects listen to (a track index) moves with them; a removed track is gone.
    std::array<int, kMaxTracks> newIndex{};
    newIndex.fill(-1);
    {
        std::size_t next = 0;
        for (std::size_t readIdx = 0; readIdx < count; ++readIdx) {
            if (survivor[readIdx]) newIndex[readIdx] = static_cast<int>(next++);
        }
    }
    const auto remap = [&](FxChain& chain) {
        for (std::size_t slot = 0; slot < kMaxFxSlots; ++slot) {
            AudioEffect* e = chain.at(slot);
            if (e == nullptr) continue;
            const int s = e->sidechainSource();
            if (s >= 0) e->setSidechainSource(static_cast<std::size_t>(s) < kMaxTracks ? newIndex[static_cast<std::size_t>(s)] : -1);
        }
    };
    for (std::size_t i = 0; i < writeIdx; ++i) {
        if (tracks_[i]) remap(tracks_[i]->fx);
    }
    for (auto& bus : returnBuses_) remap(bus.fx);
}

void Mixer::clearTracks() {
    trackCount_.store(0, std::memory_order_release);
    for (auto& t : tracks_) t.reset();
}

void Mixer::renderMaster(
    std::size_t startFrame,
    std::size_t numFrames,
    std::span<float> masterLeft,
    std::span<float> masterRight,
    bool tailOnly,
    bool liveMidi
) noexcept {
    const std::size_t framesToRender = std::min({
        numFrames,
        masterLeft.size(),
        masterRight.size(),
        scratchLeft_.size(),
        scratchRight_.size()
    });

    if (framesToRender == 0) return;

    std::fill_n(masterLeft.begin(), framesToRender, 0.0f);
    std::fill_n(masterRight.begin(), framesToRender, 0.0f);

    // Read once: a bus added while this block runs starts with the next block.
    const std::size_t busCount = std::min(returnBusesInUse_.load(std::memory_order_acquire), returnBuses_.size());

    for (std::size_t bi = 0; bi < busCount; ++bi) {
        auto& bus = returnBuses_[bi];
        const std::size_t busFrames = std::min({
            framesToRender,
            bus.accumLeft.size(),
            bus.accumRight.size()
        });
        std::fill_n(bus.accumLeft.begin(), busFrames, 0.0f);
        std::fill_n(bus.accumRight.begin(), busFrames, 0.0f);
    }

    const std::size_t activeTracks = trackCount_.load(std::memory_order_acquire);

    bool anySolo = false;
    for (std::size_t ti = 0; ti < activeTracks; ++ti) {
        const auto& mTrack = tracks_[ti];
        if (mTrack && mTrack->isSolo()) { anySolo = true; break; }
    }

    // Sidechain: a track that an effect listens to is rendered before that effect's track, and its sound
    // after the fader is kept (taps_). A loop cannot be rendered in any order: its tracks go in track order
    // and what loops back is silence.
    static_assert(kMaxSidechainTracks == kMaxTracks);
    std::array<bool, kMaxTracks> needed{};   // somebody listens to this track
    std::array<std::array<int, kMaxFxSlots>, kMaxTracks> sources{};
    std::array<std::size_t, kMaxTracks> sourceCount{};
    for (std::size_t ti = 0; ti < activeTracks; ++ti) {
        if (!tracks_[ti]) continue;
        sourceCount[ti] = tracks_[ti]->fx.sidechainSources(sources[ti].data());
        for (std::size_t k = 0; k < sourceCount[ti]; ++k) {
            const int s = sources[ti][k];
            if (s >= 0 && static_cast<std::size_t>(s) < activeTracks) needed[static_cast<std::size_t>(s)] = true;
        }
    }
    for (std::size_t bi = 0; bi < busCount; ++bi) {   // the effects of return buses listen to tracks too
        std::array<int, kMaxFxSlots> busSources{};
        const std::size_t n = returnBuses_[bi].fx.sidechainSources(busSources.data());
        for (std::size_t k = 0; k < n; ++k) {
            const int s = busSources[k];
            if (s >= 0 && static_cast<std::size_t>(s) < activeTracks) needed[static_cast<std::size_t>(s)] = true;
        }
    }
    std::array<std::size_t, kMaxTracks> order{};
    std::array<bool, kMaxTracks> placed{};
    std::size_t orderCount = 0;
    while (orderCount < activeTracks) {
        bool progress = false;
        for (std::size_t ti = 0; ti < activeTracks; ++ti) {
            if (placed[ti]) continue;
            bool ready = true;
            for (std::size_t k = 0; k < sourceCount[ti]; ++k) {
                const int s = sources[ti][k];
                if (s >= 0 && static_cast<std::size_t>(s) < activeTracks && static_cast<std::size_t>(s) != ti &&
                    !placed[static_cast<std::size_t>(s)]) {
                    ready = false;
                    break;
                }
            }
            if (!ready) continue;
            placed[ti] = true;
            order[orderCount++] = ti;
            progress = true;
        }
        if (!progress) {   // a loop: the rest in track order
            for (std::size_t ti = 0; ti < activeTracks; ++ti) {
                if (!placed[ti]) { placed[ti] = true; order[orderCount++] = ti; }
            }
        }
    }
    taps_.left.fill(nullptr);
    taps_.right.fill(nullptr);
    taps_.frames = framesToRender;

    // Plugin delay compensation: how long each track, each bus and the direct sum is held back.
    CompensationPlan plan;
    planCompensation(activeTracks, busCount, plan);
    // Automation lanes move the knobs while the song plays (not while only the tails ring out).
    if (!tailOnly) applyAutomation(startFrame, framesToRender, activeTracks, busCount, plan);
    // The tracks add into the master straight, or (when the direct sum has to wait for a slow bus) into
    // their own buffers that go through a delay line first.
    const bool directSeparate = (plan.direct > 0 || directDelayHot_) && directLeft_.size() >= framesToRender &&
                                directRight_.size() >= framesToRender;
    float* const sumL = directSeparate ? directLeft_.data() : masterLeft.data();
    float* const sumR = directSeparate ? directRight_.data() : masterRight.data();
    if (directSeparate) {
        std::fill_n(directLeft_.begin(), framesToRender, 0.0f);
        std::fill_n(directRight_.begin(), framesToRender, 0.0f);
    }

    for (std::size_t orderIdx = 0; orderIdx < activeTracks; ++orderIdx) {
        const std::size_t ti = order[orderIdx];
        const auto& mTrack = tracks_[ti];
        if (!mTrack) continue;
        if (mTrack->isRemoved()) continue;

        const bool muted = mTrack->isMuted();
        const bool soloed = mTrack->isSolo();
        const bool audible = !(muted || (anySolo && !soloed));

        // A MIDI track's synth runs every block, even when silent, so it keeps track of the
        // playhead and cuts its voices when the track is muted.
        const bool midiPlays = !tailOnly && mTrack->isMidi() && midiPatterns_ != nullptr && midiTransport_ != nullptr;
        if (midiPlays) {
            mTrack->midi->renderBlock(
                *midiPatterns_, *midiTransport_, startFrame, framesToRender, audible,
                std::span<float>(scratchMono_.data(), framesToRender));
        }
        // Stopped: only what is played live (the computer keyboard).
        const bool midiLiveOnly = tailOnly && liveMidi && mTrack->isMidi();
        if (midiLiveOnly) {
            mTrack->midi->renderLive(framesToRender, audible, std::span<float>(scratchMono_.data(), framesToRender));
        }

        if (!audible) {
            settleCompensation(mTrack->compDelay, mTrack->compDelayHot);
            continue;
        }

        ClapPluginInstance* trackPlugin = mTrack->getClapPlugin();
        const bool hasActivePlugin = !tailOnly && canRunClapPlugin(trackPlugin);
        if (!mTrack->track && !hasActivePlugin) {
            settleCompensation(mTrack->compDelay, mTrack->compDelayHot);
            continue;
        }

        const float gain = mTrack->getGain();
        bool hasActivePreFaderSend = false;
        if (gain <= 0.0f) {
            for (const auto& send : mTrack->sends) {
                if (send.enabled.load(std::memory_order_acquire) &&
                    send.preFader.load(std::memory_order_acquire) &&
                    send.level.load(std::memory_order_acquire) > 0.0f &&
                    send.busIndex.load(std::memory_order_acquire) < busCount) {
                    hasActivePreFaderSend = true;
                    break;
                }
            }
            if (!hasActivePreFaderSend) {
                settleCompensation(mTrack->compDelay, mTrack->compDelayHot);
                continue;
            }
        }

        std::fill_n(scratchLeft_.begin(), framesToRender, 0.0f);
        std::fill_n(scratchRight_.begin(), framesToRender, 0.0f);

        std::span<float> trackL(scratchLeft_.data(), framesToRender);
        std::span<float> trackR(scratchRight_.data(), framesToRender);

        if (mTrack->track && !tailOnly) {
            mTrack->track->renderStereo(startFrame, framesToRender, trackL, trackR);
        }

        if (midiPlays || midiLiveOnly) {   // the synth is mono: the same signal on both sides, before the pan
            for (std::size_t i = 0; i < framesToRender; ++i) {
                trackL[i] += scratchMono_[i];
                trackR[i] += scratchMono_[i];
            }
        }

        if (hasActivePlugin) {
            (void)trackPlugin->processStereo(
                trackL,
                trackR,
                blockSteadyTimeSamples_,
                blockMidiEvents_,
                blockTransport_,
                blockTransportStartFrame_
            );
        }

        mTrack->fx.process(trackL, trackR, &taps_);

        const PanGains panGains = computeConstantPowerPan(mTrack->getPan());
        const float leftScale = gain * panGains.left;
        const float rightScale = gain * panGains.right;

        // What the effects that listen to this track hear: its sound after the fader and pan, taken before the
        // track is held back for delay compensation (so it is as late as the track's own effects, no more;
        // the listening effect delays it to match, see FxChain::process).
        if (needed[ti] && sidechainL_[ti].size() >= framesToRender && sidechainR_[ti].size() >= framesToRender) {
            for (std::size_t i = 0; i < framesToRender; ++i) {
                sidechainL_[ti][i] = trackL[i] * leftScale;
                sidechainR_[ti][i] = trackR[i] * rightScale;
            }
            taps_.left[ti] = sidechainL_[ti].data();
            taps_.right[ti] = sidechainR_[ti].data();
            taps_.latency[ti] = mTrack->fx.latencySamples();
        }

        runCompensation(mTrack->compDelay, plan.track[ti], mTrack->compDelayHot, trackL, trackR);

        for (const auto& send : mTrack->sends) {
            if (!send.enabled.load(std::memory_order_acquire)) continue;
            if (!send.preFader.load(std::memory_order_acquire)) continue;

            const float sendLevel = send.level.load(std::memory_order_acquire);
            const std::size_t busIdx = send.busIndex.load(std::memory_order_acquire);
            if (sendLevel <= 0.0f || busIdx >= busCount) continue;

            auto& bus = returnBuses_[busIdx];
            const std::size_t busFrames = std::min({
                framesToRender,
                bus.accumLeft.size(),
                bus.accumRight.size()
            });
            for (std::size_t i = 0; i < busFrames; ++i) {
                bus.accumLeft[i] += scratchLeft_[i] * sendLevel;
                bus.accumRight[i] += scratchRight_[i] * sendLevel;
            }
        }

        for (std::size_t i = 0; i < framesToRender; ++i) {
            const float pannedL = scratchLeft_[i] * leftScale;
            const float pannedR = scratchRight_[i] * rightScale;
            scratchLeft_[i] = pannedL;
            scratchRight_[i] = pannedR;
            sumL[i] += pannedL;
            sumR[i] += pannedR;
        }

        for (const auto& send : mTrack->sends) {
            if (!send.enabled.load(std::memory_order_acquire)) continue;
            if (send.preFader.load(std::memory_order_acquire)) continue;

            const float sendLevel = send.level.load(std::memory_order_acquire);
            const std::size_t busIdx = send.busIndex.load(std::memory_order_acquire);
            if (sendLevel <= 0.0f || busIdx >= busCount) continue;

            auto& bus = returnBuses_[busIdx];
            const std::size_t busFrames = std::min({
                framesToRender,
                bus.accumLeft.size(),
                bus.accumRight.size()
            });
            for (std::size_t i = 0; i < busFrames; ++i) {
                bus.accumLeft[i] += scratchLeft_[i] * sendLevel;
                bus.accumRight[i] += scratchRight_[i] * sendLevel;
            }
        }

        mTrack->meter.recordBlock(
            std::span<const float>(scratchLeft_.data(), framesToRender),
            std::span<const float>(scratchRight_.data(), framesToRender)
        );
    }

    if (directSeparate) {   // the tracks wait for the slowest bus, then join the master
        runCompensation(directDelay_, plan.direct, directDelayHot_,
                        std::span<float>(directLeft_.data(), framesToRender),
                        std::span<float>(directRight_.data(), framesToRender));
        for (std::size_t i = 0; i < framesToRender; ++i) {
            masterLeft[i] += directLeft_[i];
            masterRight[i] += directRight_[i];
        }
    }

    for (std::size_t bi = 0; bi < busCount; ++bi) {
        auto& bus = returnBuses_[bi];
        const std::size_t busFrames = std::min({
            framesToRender,
            bus.accumLeft.size(),
            bus.accumRight.size()
        });
        if (busFrames == 0) continue;

        if (bus.isMuted()) {
            settleCompensation(bus.compDelay, bus.compDelayHot);
            bus.meter.recordBlock(
                std::span<const float>(bus.accumLeft.data(), 0),
                std::span<const float>(bus.accumRight.data(), 0)
            );
            continue;
        }

        ClapPluginInstance* busPlugin = bus.getClapPlugin();
        if (!tailOnly && canRunClapPlugin(busPlugin)) {
            (void)busPlugin->processStereo(
                std::span<float>(bus.accumLeft.data(), busFrames),
                std::span<float>(bus.accumRight.data(), busFrames),
                blockSteadyTimeSamples_,
                {},
                blockTransport_,
                blockTransportStartFrame_
            );
        }

        bus.fx.process(std::span<float>(bus.accumLeft.data(), busFrames),
                       std::span<float>(bus.accumRight.data(), busFrames), &taps_, plan.slowestTrack);
        runCompensation(bus.compDelay, plan.bus[bi], bus.compDelayHot,
                        std::span<float>(bus.accumLeft.data(), busFrames),
                        std::span<float>(bus.accumRight.data(), busFrames));

        const float busGain = bus.getGain();
        if (busGain <= 0.0f) continue;

        const PanGains busPan = computeConstantPowerPan(bus.getPan());
        const float busScaleL = busGain * busPan.left;
        const float busScaleR = busGain * busPan.right;

        for (std::size_t i = 0; i < busFrames; ++i) {
            const float outL = bus.accumLeft[i] * busScaleL;
            const float outR = bus.accumRight[i] * busScaleR;
            bus.accumLeft[i] = outL;
            bus.accumRight[i] = outR;
            masterLeft[i] += outL;
            masterRight[i] += outR;
        }

        bus.meter.recordBlock(
            std::span<const float>(bus.accumLeft.data(), busFrames),
            std::span<const float>(bus.accumRight.data(), busFrames)
        );
    }

    masterMeter_.recordBlock(
        masterLeft.first(framesToRender),
        masterRight.first(framesToRender)
    );
}

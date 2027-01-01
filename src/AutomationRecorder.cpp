#include "AutomationRecorder.hpp"

#include "ClipCommands.hpp"
#include "Mixer.hpp"
#include "UndoStack.hpp"
#include "effects/ClapEffect.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

namespace {
constexpr double kSeekBeats = 1.0;    // a bigger step forwards between two reports is a seek, not the song playing
constexpr double kBackBeats = 1e-6;   // a step backwards is a loop or a seek
constexpr float kTolerance = 0.004f;  // of the lane's range
}  // namespace

void AutomationRecorder::drain(Mixer& mixer) {
    AutomationTakeRing& ring = mixer.automationTakes();
    AutomationTakeSample s;
    while (ring.pop(s)) {
        if (!std::isfinite(s.beat)) continue;
        LaneTakes* lt = nullptr;
        for (LaneTakes& l : lanes_) {
            if (l.laneId == s.laneId && l.owner == s.owner &&
                (s.laneId != 0 || (l.kind == s.kind && l.slot == s.slot && l.param == s.param && l.clapId == s.clapId))) {
                lt = &l;
                break;
            }
        }
        if (std::isnan(s.value)) {   // the take ends
            if (lt != nullptr) lt->open = false;
            continue;
        }
        if (!std::isfinite(s.value)) continue;
        if (lt == nullptr) {
            lanes_.push_back(LaneTakes{s.owner, s.laneId, s.kind, s.slot, s.param, s.clapId, false, {}});
            lt = &lanes_.back();
        }
        bool startNew = lt->takes.empty() || !lt->open;
        lt->open = true;
        if (!startNew && !lt->takes.back().empty()) {
            const double last = lt->takes.back().back().first;
            startNew = s.beat < last - kBackBeats || s.beat > last + kSeekBeats;
        }
        if (startNew) lt->takes.emplace_back();
        lt->takes.back().emplace_back(s.beat, s.value);
    }
    (void)ring.takeDropped();   // (a lost report leaves a gap in the take; the line just bridges it)
}

std::vector<AutomationPoint> AutomationRecorder::pointsFromTake(const std::vector<Sample>& take, const AutomationTargetInfo& info) {
    // Strictly increasing beats only.
    std::vector<Sample> s;
    s.reserve(take.size());
    for (const Sample& p : take) {
        if (!std::isfinite(p.first) || !std::isfinite(p.second)) continue;
        if (!s.empty() && !(p.first > s.back().first)) continue;
        s.push_back(Sample{std::max(0.0, p.first), std::clamp(p.second, info.minValue, info.maxValue)});
    }
    std::vector<AutomationPoint> out;
    if (s.empty()) return out;

    if (info.toggle) {   // a staircase: a point where the value changes, and one at the very end
        out.push_back(AutomationPoint{s.front().first, s.front().second, AutomationShape::Hold});
        for (std::size_t i = 1; i < s.size(); ++i) {
            if (s[i].second != out.back().value) out.push_back(AutomationPoint{s[i].first, s[i].second, AutomationShape::Hold});
        }
        if (s.size() > 1 && out.back().beat < s.back().first) out.push_back(AutomationPoint{s.back().first, s.back().second, AutomationShape::Hold});
        return out;
    }

    // Thinning: keep the point that is farthest (in value) from the line between the ends, and go on inside each part.
    const float eps = kTolerance * std::max(0.0f, info.maxValue - info.minValue);
    std::vector<bool> keep(s.size(), false);
    keep.front() = keep.back() = true;
    std::vector<std::pair<std::size_t, std::size_t>> todo;
    if (s.size() > 2) todo.emplace_back(0, s.size() - 1);
    while (!todo.empty()) {
        const auto [a, b] = todo.back();
        todo.pop_back();
        float worst = 0.0f;
        std::size_t at = a;
        for (std::size_t i = a + 1; i < b; ++i) {
            const double f = (s[i].first - s[a].first) / (s[b].first - s[a].first);
            const float line = static_cast<float>(static_cast<double>(s[a].second) + f * static_cast<double>(s[b].second - s[a].second));
            const float d = std::fabs(s[i].second - line);
            if (d > worst) { worst = d; at = i; }
        }
        if (worst > eps) {
            keep[at] = true;
            if (at - a > 1) todo.emplace_back(a, at);
            if (b - at > 1) todo.emplace_back(at, b);
        }
    }
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (keep[i]) out.push_back(AutomationPoint{s[i].first, s[i].second, AutomationShape::Linear});
    }
    return out;
}

void AutomationRecorder::mergeTake(AutomationLane& lane, const std::vector<Sample>& take, const AutomationTargetInfo& info) {
    const std::vector<AutomationPoint> fresh = pointsFromTake(take, info);
    if (fresh.empty()) return;
    const double t0 = fresh.front().beat;
    const double t1 = fresh.back().beat;
    lane.removeItemsOverlapping(t0, t1);   // (an item would hide what was recorded)
    const std::vector<AutomationPoint> old = lane.points();
    lane.clear();
    for (const AutomationPoint& p : old) {
        if (p.beat < t0 || p.beat > t1) lane.insertPoint(p);
    }
    for (const AutomationPoint& p : fresh) lane.insertPoint(p);
}

// The target of a knob that had no lane: built from what the audio thread reported.
static AutomationTarget targetOf(const AutomationRecorder::LaneTakes& lt, const FxChain& fx) {
    using Kind = AutomationTarget::Kind;
    switch (static_cast<Kind>(lt.kind)) {
        case Kind::Gain: case Kind::Pan: case Kind::Mute: case Kind::Sustain: case Kind::PitchBend: case Kind::ModWheel: return AutomationTarget::simple(static_cast<Kind>(lt.kind));
        case Kind::SendLevel: return AutomationTarget::sendLevel(lt.slot);
        case Kind::EffectParam: {
            const AudioEffect* e = fx.at(lt.slot);
            if (e == nullptr || lt.param >= e->paramCount()) break;
            return AutomationTarget::fxParam(lt.slot, e->typeKey(), e->paramInfo(lt.param).name);
        }
        case Kind::ClapParam: {
            const AudioEffect* e = fx.at(lt.slot);
            if (e == nullptr || std::strcmp(e->typeKey(), "clap") != 0) break;
            return AutomationTarget::clapParam(lt.slot, static_cast<const ClapEffect*>(e)->pluginId(), lt.clapId);
        }
        case Kind::Unknown: break;
    }
    return AutomationTarget{};
}

std::size_t AutomationRecorder::finish(Mixer& mixer, UndoStack& undo) {
    std::vector<RecordAutomationCommand::Change> changes;
    std::size_t lanesChanged = 0;

    // One owner (a track or a bus) at a time, so each gets one publish.
    std::vector<std::uint16_t> owners;
    for (const LaneTakes& l : lanes_) {
        if (std::find(owners.begin(), owners.end(), l.owner) == owners.end()) owners.push_back(l.owner);
    }
    for (const std::uint16_t owner : owners) {
        const bool isBus = (owner & AutomationTakeSample::kBusFlag) != 0;
        const std::size_t index = owner & ~AutomationTakeSample::kBusFlag;
        AutomationRig* rig = nullptr;
        MixerTrack* track = nullptr;
        ReturnBus* bus = nullptr;
        if (isBus) {
            if (index > kMaxReturnBuses) continue;   // (kMaxReturnBuses itself is the master strip)
            bus = &mixer.returnBusAt(index);
            rig = &bus->automation;
        } else {
            if (index >= mixer.trackCount() || mixer.trackAt(index).isRemoved()) continue;
            track = &mixer.trackAt(index);
            rig = &track->automation;
        }
        std::vector<AutomationLane> before = rig->lanesCopy();
        std::vector<AutomationLane> after = before;
        bool changed = false;
        for (const LaneTakes& lt : lanes_) {
            if (lt.owner != owner) continue;
            if (lt.laneId == 0) {   // a knob that had no lane: make one (or use the one that was made since)
                const AutomationTarget target = targetOf(lt, isBus ? bus->fx : track->fx);
                if (target.kind == AutomationTarget::Kind::Unknown) continue;
                const AutomationTargetInfo info = isBus ? describeTarget(target, *bus) : describeTarget(target, *track);
                if (!info.valid) continue;
                AutomationLane* lane = nullptr;
                for (AutomationLane& l : after) {
                    if (l.targetParam() == target.toString()) { lane = &l; break; }
                }
                if (lane == nullptr) {
                    after.emplace_back(target.toString(), info.defaultValue);
                    lane = &after.back();
                }
                for (const std::vector<Sample>& take : lt.takes) {
                    if (!take.empty()) mergeTake(*lane, take, info);
                }
                changed = true;
                ++lanesChanged;
                continue;
            }
            for (AutomationLane& lane : after) {
                if (lane.id() != lt.laneId) continue;
                const AutomationTarget target = lane.target();
                const AutomationTargetInfo info = isBus ? describeTarget(target, *bus) : describeTarget(target, *track);
                if (!info.valid) break;
                for (const std::vector<Sample>& take : lt.takes) {
                    if (!take.empty()) mergeTake(lane, take, info);
                }
                changed = true;
                ++lanesChanged;
                break;
            }
        }
        if (changed) changes.push_back(RecordAutomationCommand::Change{rig, std::move(before), std::move(after)});
    }
    lanes_.clear();
    if (!changes.empty()) undo.execute(std::make_unique<RecordAutomationCommand>(std::move(changes)));
    return lanesChanged;
}

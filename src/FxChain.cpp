#include "FxChain.hpp"

#include "effects/ClapEffect.hpp"
#include "effects/OnePoleFilter.hpp"
#include "effects/StereoDelay.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>
#include <utility>

std::unique_ptr<AudioEffect> makeEffect(FxType type) {
    switch (type) {
        case FxType::Delay: return std::make_unique<StereoDelay>();
        case FxType::Filter: return std::make_unique<OnePoleFilter>();
    }
    return nullptr;
}

std::unique_ptr<AudioEffect> makeEffect(const std::string& typeKey) {
    for (std::size_t i = 0; i < kFxTypeCount; ++i) {
        auto e = makeEffect(static_cast<FxType>(i));
        if (e && typeKey == e->typeKey()) return e;
    }
    return nullptr;
}

std::unique_ptr<AudioEffect> cloneEffect(const AudioEffect& source) {
    if (const auto* clap = dynamic_cast<const ClapEffect*>(&source)) {
        // A second instance of the same plugin, with the same settings.
        auto copy = std::make_unique<ClapEffect>(clap->pluginPath(), clap->pluginId(), clap->pluginName());
        copy->setBypassed(source.isBypassed());
        copy->setSidechainSource(source.sidechainSource());
        copy->setState(clap->stateBlob());
        return copy;
    }
    auto copy = makeEffect(std::string(source.typeKey()));
    if (!copy) return nullptr;
    for (std::size_t i = 0; i < source.paramCount(); ++i) copy->setParam(i, source.param(i));
    copy->setBypassed(source.isBypassed());
    copy->setSidechainSource(source.sidechainSource());
    return copy;
}

float effectParamToNorm(const EffectParamInfo& info, float value) noexcept {
    if (!(info.maxValue > info.minValue)) return 0.0f;
    float n = 0.0f;
    switch (info.kind) {
        case EffectParamInfo::Kind::Log:
            if (info.minValue > 0.0f && value > 0.0f) {
                n = std::log(value / info.minValue) / std::log(info.maxValue / info.minValue);
            }
            break;
        case EffectParamInfo::Kind::Choice:
        case EffectParamInfo::Kind::Linear:
            n = (value - info.minValue) / (info.maxValue - info.minValue);
            break;
    }
    return std::isfinite(n) ? std::clamp(n, 0.0f, 1.0f) : 0.0f;
}

float effectParamFromNorm(const EffectParamInfo& info, float norm) noexcept {
    const float n = std::isfinite(norm) ? std::clamp(norm, 0.0f, 1.0f) : 0.0f;
    switch (info.kind) {
        case EffectParamInfo::Kind::Log:
            if (info.minValue > 0.0f) return info.minValue * std::pow(info.maxValue / info.minValue, n);
            return info.minValue + n * (info.maxValue - info.minValue);
        case EffectParamInfo::Kind::Choice:
            return std::round(n * static_cast<float>(std::max(info.choiceCount - 1, 0)));
        case EffectParamInfo::Kind::Linear:
            break;
    }
    return info.minValue + n * (info.maxValue - info.minValue);
}

void formatEffectParam(const EffectParamInfo& info, float value, char* out, std::size_t size) noexcept {
    if (out == nullptr || size == 0) return;
    out[0] = '\0';
    if (info.kind == EffectParamInfo::Kind::Choice) {
        const int i = std::clamp(static_cast<int>(std::lround(value)), 0, std::max(info.choiceCount - 1, 0));
        if (info.choices != nullptr && i < info.choiceCount) std::snprintf(out, size, "%s", info.choices[i]);
        return;
    }
    if (std::strcmp(info.unit, "%") == 0) {
        std::snprintf(out, size, "%d%%", static_cast<int>(std::lround(value * 100.0f)));
    } else if (std::strcmp(info.unit, "Hz") == 0 && value >= 1000.0f) {
        std::snprintf(out, size, "%.1f kHz", static_cast<double>(value) / 1000.0);
    } else {
        std::snprintf(out, size, "%d %s", static_cast<int>(std::lround(value)), info.unit);
    }
}

void FxChain::prepare(double sampleRate, std::size_t maxFrames) {
    configure(sampleRate, maxFrames);
    for (auto& s : slots_) {
        if (!s.owner) continue;
        s.owner->prepare(sampleRate_, maxFrames_);
        prepareSidechain(s);
    }
    updateLatency();   // a plugin knows its latency only once it is prepared
}

void FxChain::prepareSidechain(Slot& slot) const {
    if (!slot.owner || !slot.owner->hasSidechainInput()) return;
    slot.scLeft.assign(maxFrames_, 0.0f);
    slot.scRight.assign(maxFrames_, 0.0f);
    slot.scDelay.prepare(static_cast<std::size_t>(sampleRate_ * 0.75));   // as much as the mixer's compensation
    slot.scHot = false;
}

void FxChain::updateLatency() noexcept {
    std::uint64_t sum = 0;
    for (auto& s : slots_) {
        s.latencyBefore.store(static_cast<std::uint32_t>(std::min<std::uint64_t>(sum, 0xFFFFFFFFu)), std::memory_order_release);
        if (s.owner) sum += s.owner->latencySamples();
    }
    constexpr std::uint64_t kMax = 0xFFFFFFFFu;
    latency_.store(static_cast<std::uint32_t>(sum < kMax ? sum : kMax), std::memory_order_release);
}

std::size_t FxChain::count() const noexcept {
    std::size_t n = 0;
    for (const auto& s : slots_) n += s.owner ? 1u : 0u;
    return n;
}

std::size_t FxChain::firstFree() const noexcept {
    for (std::size_t i = 0; i < kMaxFxSlots; ++i) {
        if (!slots_[i].owner) return i;
    }
    return kMaxFxSlots;
}

bool FxChain::insert(std::size_t slot, std::unique_ptr<AudioEffect> effect) {
    if (!effect || slot >= kMaxFxSlots || slots_[slot].owner) return false;
    effect->prepare(sampleRate_, maxFrames_);   // allocates: done before the audio thread can see it
    AudioEffect* raw = effect.get();
    slots_[slot].owner = std::move(effect);
    prepareSidechain(slots_[slot]);
    slots_[slot].live.store(raw, std::memory_order_seq_cst);
    updateLatency();
    return true;
}

std::unique_ptr<AudioEffect> FxChain::remove(std::size_t slot) {
    if (slot >= kMaxFxSlots || !slots_[slot].owner) return nullptr;
    // Take it away from the audio thread first. Then wait until the audio thread is not inside
    // process(): from then on its next block reads the empty slot. (All seq_cst, so one of the two
    // threads always sees the other's store.)
    slots_[slot].live.store(nullptr, std::memory_order_seq_cst);
    using clock = std::chrono::steady_clock;
    const auto giveUp = clock::now() + std::chrono::milliseconds(250);
    while (busy_.load(std::memory_order_seq_cst)) {
        if (clock::now() > giveUp) {
            (void)slots_[slot].owner.release();   // leaked on purpose, see the header
            updateLatency();
            return nullptr;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    if (slots_[slot].owner) slots_[slot].owner->leftChain();
    std::unique_ptr<AudioEffect> removed = std::move(slots_[slot].owner);
    updateLatency();
    return removed;
}

bool FxChain::swapSlots(std::size_t a, std::size_t b) {
    if (a >= kMaxFxSlots || b >= kMaxFxSlots || a == b) return false;
    if (!slots_[a].owner && !slots_[b].owner) return false;
    // Same handshake as remove(): take both away, wait until the audio thread is not inside process().
    slots_[a].live.store(nullptr, std::memory_order_seq_cst);
    slots_[b].live.store(nullptr, std::memory_order_seq_cst);
    using clock = std::chrono::steady_clock;
    const auto giveUp = clock::now() + std::chrono::milliseconds(250);
    bool stuck = false;
    while (busy_.load(std::memory_order_seq_cst)) {
        if (clock::now() > giveUp) { stuck = true; break; }
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    if (!stuck) {
        std::swap(slots_[a].owner, slots_[b].owner);
        prepareSidechain(slots_[a]);   // sidechain buffers belong to the slot, not the effect
        prepareSidechain(slots_[b]);
    }
    // (stuck: put everything back as it was; nothing was freed, so the audio thread can use it again)
    slots_[a].live.store(slots_[a].owner.get(), std::memory_order_seq_cst);
    slots_[b].live.store(slots_[b].owner.get(), std::memory_order_seq_cst);
    updateLatency();
    return !stuck;
}

void FxChain::clear() {
    for (std::size_t i = 0; i < kMaxFxSlots; ++i) (void)remove(i);
}

void FxChain::copyFrom(const FxChain& other) {
    clear();
    for (std::size_t i = 0; i < kMaxFxSlots; ++i) {
        if (const AudioEffect* e = other.at(i)) (void)insert(i, cloneEffect(*e));
    }
}

namespace {
// The index of the knob called `name` in `e` (when `e` is of type `typeKey`), else paramCount().
std::size_t findParam(const AudioEffect* e, const char* typeKey, const char* name) noexcept {
    if (e == nullptr || std::strcmp(e->typeKey(), typeKey) != 0) return static_cast<std::size_t>(-1);
    for (std::size_t i = 0; i < e->paramCount(); ++i) {
        if (std::strcmp(e->paramInfo(i).name, name) == 0) return i;
    }
    return static_cast<std::size_t>(-1);
}
}  // namespace

bool FxChain::automateParam(std::size_t slot, const char* typeKey, const char* paramName, float value, float* applied) noexcept {
    if (slot >= kMaxFxSlots || typeKey == nullptr || paramName == nullptr || !std::isfinite(value)) return false;
    busy_.store(true, std::memory_order_seq_cst);   // same handshake as process(): remove() waits for us
    bool done = false;
    AudioEffect* e = slots_[slot].live.load(std::memory_order_seq_cst);
    if (const std::size_t i = findParam(e, typeKey, paramName); i != static_cast<std::size_t>(-1)) {
        const EffectParamInfo info = e->paramInfo(i);
        float v = std::clamp(value, info.minValue, info.maxValue);
        if (info.kind == EffectParamInfo::Kind::Choice) v = std::round(v);
        e->setParam(i, v);
        if (applied != nullptr) *applied = e->param(i);
        done = true;
    }
    busy_.store(false, std::memory_order_seq_cst);
    return done;
}

namespace {
// The effect, if it is a CLAP effect of this plugin (an empty id matches any).
ClapEffect* asClap(AudioEffect* e, const std::string& pluginId) noexcept {
    if (e == nullptr || std::strcmp(e->typeKey(), "clap") != 0) return nullptr;
    auto* c = static_cast<ClapEffect*>(e);
    return (pluginId.empty() || pluginId == c->pluginId()) ? c : nullptr;
}
}  // namespace

bool FxChain::queueClapParam(std::size_t slot, const std::string& pluginId, std::uint32_t paramId, double value, std::uint32_t offset) noexcept {
    if (slot >= kMaxFxSlots || !std::isfinite(value)) return false;
    busy_.store(true, std::memory_order_seq_cst);   // same handshake as process(): remove() waits for us
    bool done = false;
    if (ClapEffect* c = asClap(slots_[slot].live.load(std::memory_order_seq_cst), pluginId)) done = c->queueParam(paramId, value, offset);
    busy_.store(false, std::memory_order_seq_cst);
    return done;
}

bool FxChain::clapMove(std::size_t slot, const std::string& pluginId, std::uint32_t paramId, double& value) const noexcept {
    if (slot >= kMaxFxSlots) return false;
    busy_.store(true, std::memory_order_seq_cst);
    bool found = false;
    if (const ClapEffect* c = asClap(slots_[slot].live.load(std::memory_order_seq_cst), pluginId)) {
        for (const ClapPluginInstance::ParamMove& m : c->paramMoves()) {
            if (m.id == paramId) { value = m.value; found = true; }   // (the newest one wins)
        }
    }
    busy_.store(false, std::memory_order_seq_cst);
    return found;
}

void FxChain::clearClapMoves() noexcept {
    busy_.store(true, std::memory_order_seq_cst);
    for (auto& s : slots_) {
        if (ClapEffect* c = asClap(s.live.load(std::memory_order_seq_cst), std::string())) c->clearParamMoves();
    }
    busy_.store(false, std::memory_order_seq_cst);
}

int FxChain::paramIndexOf(std::size_t slot, const char* typeKey, const char* paramName) const noexcept {
    if (slot >= kMaxFxSlots || typeKey == nullptr || paramName == nullptr) return -1;
    busy_.store(true, std::memory_order_seq_cst);
    const std::size_t i = findParam(slots_[slot].live.load(std::memory_order_seq_cst), typeKey, paramName);
    busy_.store(false, std::memory_order_seq_cst);
    return i == static_cast<std::size_t>(-1) ? -1 : static_cast<int>(i);
}

std::size_t FxChain::paramCountAt(std::size_t slot) const noexcept {
    if (slot >= kMaxFxSlots) return 0;
    busy_.store(true, std::memory_order_seq_cst);
    const AudioEffect* e = slots_[slot].live.load(std::memory_order_seq_cst);
    const std::size_t n = e != nullptr ? e->paramCount() : 0;
    busy_.store(false, std::memory_order_seq_cst);
    return n;
}

bool FxChain::readParamIndex(std::size_t slot, std::size_t index, float& value) const noexcept {
    if (slot >= kMaxFxSlots) return false;
    busy_.store(true, std::memory_order_seq_cst);
    bool done = false;
    if (const AudioEffect* e = slots_[slot].live.load(std::memory_order_seq_cst); e != nullptr && index < e->paramCount()) {
        value = e->param(index);
        done = true;
    }
    busy_.store(false, std::memory_order_seq_cst);
    return done;
}

std::size_t FxChain::copyClapMoves(std::size_t slot, ClapMove* out, std::size_t max) const noexcept {
    if (slot >= kMaxFxSlots || out == nullptr) return 0;
    busy_.store(true, std::memory_order_seq_cst);
    std::size_t n = 0;
    if (const ClapEffect* c = asClap(slots_[slot].live.load(std::memory_order_seq_cst), std::string())) {
        for (const ClapPluginInstance::ParamMove& m : c->paramMoves()) {
            if (n >= max) break;
            out[n++] = ClapMove{m.id, m.value};
        }
    }
    busy_.store(false, std::memory_order_seq_cst);
    return n;
}

bool FxChain::readParam(std::size_t slot, const char* typeKey, const char* paramName, float& value) const noexcept {
    if (slot >= kMaxFxSlots || typeKey == nullptr || paramName == nullptr) return false;
    busy_.store(true, std::memory_order_seq_cst);
    bool done = false;
    const AudioEffect* e = slots_[slot].live.load(std::memory_order_seq_cst);
    if (const std::size_t i = findParam(e, typeKey, paramName); i != static_cast<std::size_t>(-1)) {
        value = e->param(i);
        done = true;
    }
    busy_.store(false, std::memory_order_seq_cst);
    return done;
}

bool FxChain::active() const noexcept {
    for (const auto& s : slots_) {
        if (s.live.load(std::memory_order_acquire) != nullptr) return true;
    }
    return false;
}

void FxChain::reset() noexcept {
    busy_.store(true, std::memory_order_seq_cst);   // same handshake as process(): remove() waits for us
    for (auto& s : slots_) {
        if (AudioEffect* e = s.live.load(std::memory_order_seq_cst)) e->reset();
        s.scDelay.forget(s.scHot);
    }
    busy_.store(false, std::memory_order_seq_cst);
}

void FxChain::process(std::span<float> left, std::span<float> right) noexcept {
    process(left, right, nullptr);
}

void FxChain::process(std::span<float> left, std::span<float> right, const SidechainTaps* taps,
                      std::uint32_t inputLatency) noexcept {
    busy_.store(true, std::memory_order_seq_cst);
    for (auto& s : slots_) {
        AudioEffect* e = s.live.load(std::memory_order_seq_cst);
        if (e == nullptr) continue;
        if (!e->hasSidechainInput()) { e->process(left, right); continue; }
        std::span<const float> scL, scR;
        const int src = e->sidechainSource();
        bool tapped = false;
        if (taps != nullptr && src >= 0 && static_cast<std::size_t>(src) < kMaxSidechainTracks) {
            const auto i = static_cast<std::size_t>(src);
            const std::size_t n = std::min({taps->frames, left.size(), right.size()});
            if (taps->left[i] != nullptr && taps->right[i] != nullptr) {
                tapped = true;
                // The source is as late as its own effects; the sound this effect works on is as late as the
                // chain before it. Hold the source back by the difference (it cannot be brought forward).
                const std::uint64_t mine = static_cast<std::uint64_t>(inputLatency) + s.latencyBefore.load(std::memory_order_acquire);
                const std::size_t want = mine > taps->latency[i] ? static_cast<std::size_t>(mine - taps->latency[i]) : 0u;
                if ((want > 0 || s.scHot) && s.scLeft.size() >= n && s.scRight.size() >= n) {
                    std::copy_n(taps->left[i], n, s.scLeft.data());
                    std::copy_n(taps->right[i], n, s.scRight.data());
                    s.scDelay.processDelayed(want, s.scHot, std::span<float>(s.scLeft.data(), n),
                                             std::span<float>(s.scRight.data(), n));
                    scL = std::span<const float>(s.scLeft.data(), n);
                    scR = std::span<const float>(s.scRight.data(), n);
                } else {
                    scL = std::span<const float>(taps->left[i], n);
                    scR = std::span<const float>(taps->right[i], n);
                }
            }
        }
        if (!tapped) s.scDelay.forget(s.scHot);
        e->processSidechain(left, right, scL, scR);
    }
    busy_.store(false, std::memory_order_seq_cst);
}

std::size_t FxChain::sidechainSources(int* out) const noexcept {
    std::size_t n = 0;
    busy_.store(true, std::memory_order_seq_cst);   // same handshake as process()
    for (const auto& s : slots_) {
        const AudioEffect* e = s.live.load(std::memory_order_seq_cst);
        if (e != nullptr && e->hasSidechainInput()) out[n++] = e->sidechainSource();
    }
    busy_.store(false, std::memory_order_seq_cst);
    return n;
}

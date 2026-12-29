#pragma once

#include "LatencyCompensator.hpp"
#include "effects/AudioEffect.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

// The effect slots of one track or one return bus. Slots run in order; an empty slot is skipped.
// The UI thread puts effects in and takes them out; the audio thread only runs them.
inline constexpr std::size_t kMaxFxSlots = 8;

enum class FxType : std::uint8_t { Delay = 0, Filter = 1 };
inline constexpr std::size_t kFxTypeCount = 2;

[[nodiscard]] std::unique_ptr<AudioEffect> makeEffect(FxType type);
// The effect named by a project file's "type" (see AudioEffect::typeKey). Null when unknown.
[[nodiscard]] std::unique_ptr<AudioEffect> makeEffect(const std::string& typeKey);
// A new effect of the same type with the same settings and bypass.
[[nodiscard]] std::unique_ptr<AudioEffect> cloneEffect(const AudioEffect& source);

// A parameter's slider position (0..1) and back. Choice values are 0 .. choiceCount-1.
[[nodiscard]] float effectParamToNorm(const EffectParamInfo& info, float value) noexcept;
[[nodiscard]] float effectParamFromNorm(const EffectParamInfo& info, float norm) noexcept;
// "250 ms", "35%", "Low-pass", "1.2 kHz". Writes at most `size` bytes.
void formatEffectParam(const EffectParamInfo& info, float value, char* out, std::size_t size) noexcept;

// The sound of each track after its fader, for the effects that listen to another track (sidechain).
// A null pointer = that track made no sound this block. Filled by the mixer, read by FxChain::process.
inline constexpr std::size_t kMaxSidechainTracks = 32;   // = kMaxTracks (Mixer.hpp checks)
struct SidechainTaps {
    std::array<const float*, kMaxSidechainTracks> left{};
    std::array<const float*, kMaxSidechainTracks> right{};
    std::size_t frames{0};
    // How late each tap is, in samples: the source track's own effects (its sound is taken before the track
    // is held back for delay compensation). Only meaningful where the pointer is not null.
    std::array<std::uint32_t, kMaxSidechainTracks> latency{};
};

class FxChain {
public:
    FxChain() = default;
    FxChain(const FxChain&) = delete;
    FxChain& operator=(const FxChain&) = delete;

    // UI thread. What the effects are prepared with. Call with the audio stopped (it reallocates
    // buffers); effects added later are prepared the same way.
    void prepare(double sampleRate, std::size_t maxFrames);
    // Only stores the settings for effects added later (nothing is allocated).
    void configure(double sampleRate, std::size_t maxFrames) noexcept {
        sampleRate_ = sampleRate;
        maxFrames_ = maxFrames;
    }

    // UI thread. The effect in a slot, or null. Only the UI thread ever removes effects, so the
    // pointer stays good until the UI thread removes it.
    [[nodiscard]] AudioEffect* at(std::size_t slot) const noexcept {
        return slot < kMaxFxSlots ? slots_[slot].owner.get() : nullptr;
    }
    [[nodiscard]] std::size_t count() const noexcept;
    // The first empty slot, or kMaxFxSlots when all are full.
    [[nodiscard]] std::size_t firstFree() const noexcept;

    // UI thread. Prepares the effect, then hands it to the audio thread. False (the effect is
    // dropped) when the slot is taken or out of range.
    bool insert(std::size_t slot, std::unique_ptr<AudioEffect> effect);
    // UI thread. Stops the audio thread using the effect, then gives it back. Waits for at most
    // one audio block. Null when the slot is empty. If the audio thread seems stuck the effect is
    // leaked on purpose (a use after free would be worse) and null is returned.
    [[nodiscard]] std::unique_ptr<AudioEffect> remove(std::size_t slot);
    // UI thread. Swaps what is in two slots (either may be empty), so the effects run in the other
    // order. Both are taken away from the audio thread for the time it needs to finish its block, so
    // for up to one block neither runs; nothing is allocated or destroyed. False (nothing changed)
    // when a slot is out of range, both are empty, or the audio thread seems stuck.
    bool swapSlots(std::size_t a, std::size_t b);
    void clear();
    // UI thread. Replaces this chain by copies of `other`'s effects.
    void copyFrom(const FxChain& other);

    // Audio thread. No allocation, no lock.
    void process(std::span<float> left, std::span<float> right) noexcept;
    // Same, and the effects with a sidechain input get the sound of their source track from `taps` (may be null).
    // `inputLatency` = how late the sound entering this chain already is (0 for a track; the slowest track for
    // a return bus). A sidechain effect gets its source delayed to line up with the sound it works on.
    void process(std::span<float> left, std::span<float> right, const SidechainTaps* taps,
                 std::uint32_t inputLatency = 0) noexcept;
    // Audio thread. Writes the sidechain source (a track index) of every effect that has a sidechain input
    // into `out` (at most kMaxFxSlots) and returns how many.
    std::size_t sidechainSources(int* out) const noexcept;
    // Audio thread (or with the audio stopped). Clears every effect's tail (delay lines, filter memory).
    void reset() noexcept;
    // The samples the whole chain delays the sound by: the sum of its effects' latencySamples(). A bypassed
    // effect still counts (its latency stays, so switching it on or off does not shift the timing). Worked
    // out on the UI thread whenever the chain changes (prepare, insert, remove, swap, clear, copy), so any
    // thread may read it.
    [[nodiscard]] std::uint32_t latencySamples() const noexcept { return latency_.load(std::memory_order_acquire); }
    // UI thread. Asks every effect again and stores the new sum. The chain calls it itself; call it when a
    // plugin says its latency changed.
    void updateLatency() noexcept;
    // Audio thread (automation). Sets one knob of the effect in `slot`, but only when that effect is of type
    // `typeKey` and has a knob called `paramName` (else nothing happens and false comes back). The value is
    // kept inside the knob's range; a Choice knob takes the nearest whole number.
    // `applied` gets the value the knob really has afterwards.
    bool automateParam(std::size_t slot, const char* typeKey, const char* paramName, float value, float* applied = nullptr) noexcept;
    // Audio thread. Parameters of a CLAP effect (an empty pluginId matches any plugin):
    // gives it a value for its next block, `offset` frames in. False: no such effect, or it cannot take it now.
    bool queueClapParam(std::size_t slot, const std::string& pluginId, std::uint32_t paramId, double value, std::uint32_t offset) noexcept;
    // The newest value the plugin set itself (in its window) for this parameter since the last clearClapMoves().
    bool clapMove(std::size_t slot, const std::string& pluginId, std::uint32_t paramId, double& value) const noexcept;
    void clearClapMoves() noexcept;   // every slot
    // Audio thread (the Auto button, see Mixer::applyAutomation). The number of the knob called `paramName` in the
    // effect of type `typeKey` in `slot`, or -1. How many knobs the effect in `slot` has (0 for none; a CLAP
    // effect has none of this kind). The value of knob number `index`.
    [[nodiscard]] int paramIndexOf(std::size_t slot, const char* typeKey, const char* paramName) const noexcept;
    [[nodiscard]] std::size_t paramCountAt(std::size_t slot) const noexcept;
    bool readParamIndex(std::size_t slot, std::size_t index, float& value) const noexcept;
    // Audio thread. What the CLAP effect in `slot` changed itself since clearClapMoves(): up to `max` of them, newest last.
    struct ClapMove {
        std::uint32_t id{0};
        double value{0.0};
    };
    std::size_t copyClapMoves(std::size_t slot, ClapMove* out, std::size_t max) const noexcept;
    // Audio thread. The knob's value now; false when the effect or the knob is not there.
    bool readParam(std::size_t slot, const char* typeKey, const char* paramName, float& value) const noexcept;
    // Audio thread. The latency of the effects before `slot`: sound that reaches the slot is that late.
    [[nodiscard]] std::uint32_t latencyBeforeSlot(std::size_t slot) const noexcept {
        return slot < kMaxFxSlots ? slots_[slot].latencyBefore.load(std::memory_order_acquire) : 0u;
    }
    // Audio thread. True when at least one effect is in the chain.
    [[nodiscard]] bool active() const noexcept;

private:
    struct Slot {
        std::atomic<AudioEffect*> live{nullptr};   // what the audio thread runs
        std::unique_ptr<AudioEffect> owner;        // UI thread only
        std::atomic<std::uint32_t> latencyBefore{0};   // the latency of the effects in the slots before this one
        // For an effect with a sidechain input: its source, delayed. Sized when the effect is put in.
        SampleDelayLine scDelay;
        std::vector<float> scLeft;
        std::vector<float> scRight;
        bool scHot{false};   // audio thread only
    };
    void prepareSidechain(Slot& slot) const;
    std::array<Slot, kMaxFxSlots> slots_{};
    std::atomic<std::uint32_t> latency_{0};
    mutable std::atomic<bool> busy_{false};   // the audio thread is inside process()
    double sampleRate_{48000.0};
    std::size_t maxFrames_{1024};
};

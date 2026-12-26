#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>

// What the UI and the project file need to know about one knob of an effect.
struct EffectParamInfo {
    enum class Kind : std::uint8_t {
        Linear,   // the slider moves the value evenly
        Log,      // the slider moves it evenly in octaves (cutoff frequencies); min must be > 0
        Choice    // whole numbers 0 .. choiceCount-1, one name each; a click steps to the next
    };
    const char* name{""};
    Kind kind{Kind::Linear};
    float minValue{0.0f};
    float maxValue{1.0f};
    float defaultValue{0.0f};
    const char* unit{""};   // shown after the number. "%" = the value is 0..1 and shown as 0..100
    const char* const* choices{nullptr};
    int choiceCount{0};
};

class AudioEffect {
public:
    virtual ~AudioEffect() = default;

    // The name written to project files ("delay") and the name shown to the user ("Delay").
    [[nodiscard]] virtual const char* typeKey() const noexcept = 0;
    [[nodiscard]] virtual const char* typeName() const noexcept = 0;

    // The knobs. Setting one is safe while audio runs (the values are atomics in the effect).
    [[nodiscard]] virtual std::size_t paramCount() const noexcept { return 0; }
    [[nodiscard]] virtual EffectParamInfo paramInfo(std::size_t /*index*/) const noexcept { return {}; }
    [[nodiscard]] virtual float param(std::size_t /*index*/) const noexcept { return 0.0f; }
    virtual void setParam(std::size_t /*index*/, float /*value*/) noexcept {}

    // UI thread: the effect was taken out of its chain (a plugin closes its window here).
    virtual void leftChain() noexcept {}

    // Called on setup/control thread to configure sample rate and preallocate buffers.
    virtual void prepare(double sampleRate, std::size_t maxBlockFrames) = 0;

    // Clears internal filter/delay state without allocating.
    virtual void reset() noexcept = 0;

    // Real-time audio thread entry point: processes left/right spans in place.
    // Must perform zero heap allocations and zero locks.
    virtual void process(std::span<float> left, std::span<float> right) noexcept = 0;

    void setBypassed(bool bypassed) noexcept {
        bypassed_.store(bypassed, std::memory_order_release);
    }

    [[nodiscard]] bool isBypassed() const noexcept {
        return bypassed_.load(std::memory_order_acquire);
    }

protected:
    [[nodiscard]] std::size_t effectiveFrameCount(std::span<float> left, std::span<float> right) const noexcept {
        return left.size() < right.size() ? left.size() : right.size();
    }

private:
    std::atomic<bool> bypassed_{false};
};

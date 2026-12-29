#pragma once

#include "AutomationTarget.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <string_view>
#include <cstddef>
#include <cmath>
#include <span>
#include <string>
#include <utility>
#include <vector>

// How an armed lane records the hand moves of its knob while playing (not saved).
enum class AutomationRecordMode : std::uint8_t {
    Off,
    Latch,   // from the first move until playback stops
    Touch    // only while the mouse button is held; on release the lane takes the knob back
};

// A breakpoint. `beat` is the position in quarter-note beats from the song start (not frames), so a
// tempo change or another sample rate keeps the curve with the music.
// How the value moves from a point to the next one (the shape belongs to the point it starts at; the last
// point's shape is not used).
enum class AutomationShape : std::uint8_t {
    Linear,   // a straight line
    Hold,     // stays at this point's value, then jumps at the next point (a staircase)
    Smooth    // a cosine S-curve: eases out of this point and into the next
};

[[nodiscard]] inline const char* automationShapeName(AutomationShape s) noexcept {
    switch (s) {
        case AutomationShape::Hold: return "hold";
        case AutomationShape::Smooth: return "smooth";
        case AutomationShape::Linear: break;
    }
    return "linear";
}

// An unknown name is Linear.
[[nodiscard]] inline AutomationShape automationShapeFromName(std::string_view name) noexcept {
    if (name == "hold") return AutomationShape::Hold;
    if (name == "smooth") return AutomationShape::Smooth;
    return AutomationShape::Linear;
}

struct AutomationPoint {
    double beat{0.0};
    float value{0.0f};
    AutomationShape shape{AutomationShape::Linear};
    // Bends the segment that starts here (not for Hold): 0 = as the shape is, above 0 it stays near the start value
    // longer and rises late, below 0 it leaves quickly and settles early. -1 .. 1, never overshoots.
    float tension{0.0f};
};

class AutomationLane {
public:
    explicit AutomationLane(std::string targetParam = {}, float defaultValue = 1.0f)
        : id_(nextId()),
          targetParam_(std::move(targetParam)),
          defaultValue_(defaultValue) {}

    // A number that tells this lane from every other lane made in this run (copies keep it). Not saved. The
    // recorder uses it to find the lane again after the lanes were published anew.
    [[nodiscard]] std::uint32_t id() const noexcept { return id_; }
    // Record-armed: while playing, a hand move of this lane's knob is recorded into the lane. Not saved.
    void setRecordMode(AutomationRecordMode mode) noexcept { mode_ = mode; }
    [[nodiscard]] AutomationRecordMode recordMode() const noexcept { return mode_; }
    [[nodiscard]] bool armed() const noexcept { return mode_ != AutomationRecordMode::Off; }

    void setTargetParam(std::string param) { targetParam_ = std::move(param); }
    [[nodiscard]] const std::string& targetParam() const noexcept { return targetParam_; }
    // The same text as a parsed id (see AutomationTarget). Not for the audio thread: it builds strings.
    void setTarget(const AutomationTarget& target) { targetParam_ = target.toString(); }
    [[nodiscard]] AutomationTarget target() const { return AutomationTarget::parse(targetParam_); }

    void setDefaultValue(float value) noexcept { defaultValue_ = value; }
    [[nodiscard]] float defaultValue() const noexcept { return defaultValue_; }

    void clear() noexcept { points_.clear(); }
    [[nodiscard]] bool empty() const noexcept { return points_.empty(); }
    [[nodiscard]] std::size_t size() const noexcept { return points_.size(); }
    [[nodiscard]] const std::vector<AutomationPoint>& points() const noexcept { return points_; }

    // Inserts or replaces a point at `beat` while keeping points sorted by beat. A beat that is not a
    // finite number, or is below 0, is ignored / clamped to 0.
    // A new point gets `shape`; a point that is replaced keeps its own shape.
    void addOrSetPoint(double beat, float value, AutomationShape shape = AutomationShape::Linear) {
        if (!std::isfinite(beat)) return;
        beat = std::max(0.0, beat);
        auto it = std::lower_bound(
            points_.begin(), points_.end(), beat,
            [](const AutomationPoint& pt, double b) noexcept { return pt.beat < b; }
        );

        if (it != points_.end() && it->beat == beat) {
            it->value = value;
        } else {
            points_.insert(it, AutomationPoint{.beat = beat, .value = value, .shape = shape});
        }
    }

    // The segment that starts at point `index`. False when there is no such point.
    bool setShape(std::size_t index, AutomationShape shape) noexcept {
        if (index >= points_.size()) return false;
        points_[index].shape = shape;
        return true;
    }

    bool setTension(std::size_t index, float tension) noexcept {
        if (index >= points_.size() || !std::isfinite(tension)) return false;
        points_[index].tension = std::clamp(tension, -1.0f, 1.0f);
        return true;
    }

    // Puts a whole point (shape and tension too) at its beat, replacing what was there.
    void insertPoint(const AutomationPoint& p) {
        if (!std::isfinite(p.beat) || !std::isfinite(p.value)) return;
        addOrSetPoint(p.beat, p.value, p.shape);
        const auto it = std::lower_bound(points_.begin(), points_.end(), std::max(0.0, p.beat),
                                         [](const AutomationPoint& pt, double b) noexcept { return pt.beat < b; });
        if (it != points_.end()) {
            it->shape = p.shape;
            it->tension = std::isfinite(p.tension) ? std::clamp(p.tension, -1.0f, 1.0f) : 0.0f;
        }
    }

    // Moves point `index` to a new beat and value. The caller keeps the beat between the neighbours
    // (the order must stay sorted); a beat outside them is clamped here with a small gap.
    bool movePoint(std::size_t index, double beat, float value) noexcept {
        if (index >= points_.size() || !std::isfinite(beat)) return false;
        constexpr double kGap = 1e-3;
        const double lo = index == 0 ? 0.0 : points_[index - 1].beat + kGap;
        const double hi = index + 1 >= points_.size() ? 1e9 : points_[index + 1].beat - kGap;
        points_[index].beat = std::clamp(beat, lo, std::max(lo, hi));
        points_[index].value = value;
        return true;
    }

    bool removePointIndex(std::size_t index) {
        if (index >= points_.size()) return false;
        points_.erase(points_.begin() + static_cast<std::ptrdiff_t>(index));
        return true;
    }

    bool removePointAt(double beat) {
        auto it = std::lower_bound(
            points_.begin(), points_.end(), beat,
            [](const AutomationPoint& pt, double b) noexcept { return pt.beat < b; }
        );
        if (it != points_.end() && it->beat == beat) {
            points_.erase(it);
            return true;
        }
        return false;
    }

    // Real-time safe read: no allocations or locks. Between two points the first point's shape decides;
    // flat before the first and after the last; the default value when there are no points.
    [[nodiscard]] float valueAtBeat(double beat) const noexcept {
        if (points_.empty()) return defaultValue_;
        if (!(beat > points_.front().beat)) return points_.front().value;   // (also a NaN)
        if (beat >= points_.back().beat) return points_.back().value;

        const auto upper = std::upper_bound(
            points_.begin(), points_.end(), beat,
            [](double b, const AutomationPoint& pt) noexcept { return b < pt.beat; }
        );
        return interpolate(*(upper - 1), *upper, beat);
    }

    // The same for a position in frames; `framesPerBeat` = sampleRate * 60 / bpm.
    [[nodiscard]] float valueAtFrame(std::size_t frame, double framesPerBeat) const noexcept {
        if (!(framesPerBeat > 0.0)) return defaultValue_;
        return valueAtBeat(static_cast<double>(frame) / framesPerBeat);
    }

    // Fills `outValues` with per-sample values starting at `startFrame`.
    void evaluateBlock(std::size_t startFrame, std::size_t numFrames, double framesPerBeat,
                       std::span<float> outValues) const noexcept {
        const std::size_t count = std::min(numFrames, outValues.size());
        if (count == 0) return;
        if (points_.empty() || !(framesPerBeat > 0.0)) {
            std::fill_n(outValues.begin(), count, defaultValue_);
            return;
        }

        // Find the first point after the block start once, then move on as the position grows.
        const double startBeat = static_cast<double>(startFrame) / framesPerBeat;
        std::size_t idx = static_cast<std::size_t>(
            std::upper_bound(
                points_.begin(), points_.end(), startBeat,
                [](double b, const AutomationPoint& pt) noexcept { return b < pt.beat; }
            ) - points_.begin()
        );

        for (std::size_t i = 0; i < count; ++i) {
            const double beat = static_cast<double>(startFrame + i) / framesPerBeat;
            while (idx < points_.size() && points_[idx].beat <= beat) ++idx;
            if (idx == 0) {
                outValues[i] = points_.front().value;
            } else if (idx >= points_.size()) {
                outValues[i] = points_.back().value;
            } else {
                outValues[i] = interpolate(points_[idx - 1], points_[idx], beat);
            }
        }
    }

private:
    [[nodiscard]] static float interpolate(const AutomationPoint& p0, const AutomationPoint& p1, double beat) noexcept {
        const double span = p1.beat - p0.beat;
        if (!(span > 0.0)) return p1.value;
        if (p0.shape == AutomationShape::Hold) return p0.value;   // jumps to p1 when its beat is reached
        double alpha = (beat - p0.beat) / span;
        if (p0.shape == AutomationShape::Smooth) alpha = 0.5 - 0.5 * std::cos(alpha * 3.14159265358979323846);
        if (p0.tension != 0.0f) alpha = std::pow(alpha, std::exp2(2.0 * static_cast<double>(p0.tension)));
        return static_cast<float>(static_cast<double>(p0.value) + alpha * static_cast<double>(p1.value - p0.value));
    }

    [[nodiscard]] static std::uint32_t nextId() noexcept {
        static std::atomic<std::uint32_t> counter{1};
        return counter.fetch_add(1, std::memory_order_relaxed);
    }

    std::uint32_t id_{0};
    AutomationRecordMode mode_{AutomationRecordMode::Off};
    std::string targetParam_;
    float defaultValue_{1.0f};
    std::vector<AutomationPoint> points_;
};

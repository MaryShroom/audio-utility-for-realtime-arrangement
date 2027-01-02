#pragma once

// Curve of one automated knob, in beats. valueAtBeat() / evaluateBlock() do not allocate;
// edits are UI thread only and reach the audio thread through AutomationRig::publish().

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
    Touch,   // only while the mouse button is held; on release the lane takes the knob back
    Write    // from the moment playback starts, whatever the hand does: the knob's value is recorded all the time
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

// A stretch of curve that can be put on a lane more than once (an "automation item"). `points` are in the
// pattern's own beats, 0 .. length. Items that use the same pattern share it: bend it once and every one of
// them changes.
struct AutomationPattern {
    std::uint32_t id{0};
    double length{4.0};
    std::vector<AutomationPoint> points;
};

// Where a pattern plays on the lane: from `start` for `length` beats, starting over when the pattern ends (so a
// longer item loops it). Where items follow each other the later start wins, so an item ends where the next
// one begins. Outside every item the lane's own points apply, as before.
struct AutomationItem {
    std::uint32_t pattern{0};
    double start{0.0};
    double length{4.0};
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
        const double lo = (index == 0) ? 0.0 : points_[index - 1].beat + kGap;
        const double hi = (index + 1 >= points_.size())
                            ? 1e9
                            : points_[index + 1].beat - kGap;

        if (lo <= hi) {
            // Normal case: room between neighbours.
            points_[index].beat = std::clamp(beat, lo, hi);
        } else {
            // Neighbours closer than 2*kGap: keep order, do not invent a beat past them.
            const double mid = (index == 0)
                ? 0.0
                : 0.5 * (points_[index - 1].beat + points_[index + 1].beat);
            points_[index].beat = mid;
        }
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

    // ---- Items (see AutomationItem). Everything here is for the UI thread, except the reads. ----
    [[nodiscard]] const std::vector<AutomationItem>& items() const noexcept { return items_; }
    [[nodiscard]] const std::vector<AutomationPattern>& patterns() const noexcept { return patterns_; }
    [[nodiscard]] const AutomationPattern* findPattern(std::uint32_t id) const noexcept {
        for (const AutomationPattern& p : patterns_) if (p.id == id) return &p;
        return nullptr;
    }

    // A new pattern; returns its id (0 = refused). Points are sorted and clamped into 0 .. length.
    std::uint32_t addPattern(double length, std::vector<AutomationPoint> points) {
        if (!(length > 0.0) || !std::isfinite(length)) return 0;
        std::uint32_t id = 1;
        for (const AutomationPattern& p : patterns_) id = std::max(id, p.id + 1);
        patterns_.push_back(AutomationPattern{id, length, {}});
        setPatternPoints(id, std::move(points));
        return id;
    }
    // Replaces a pattern's points (sorted, clamped into 0 .. length, doubles at one beat dropped).
    bool setPatternPoints(std::uint32_t id, std::vector<AutomationPoint> points) {
        for (AutomationPattern& p : patterns_) {
            if (p.id != id) continue;
            points.erase(std::remove_if(points.begin(), points.end(), [](const AutomationPoint& pt) noexcept {
                             return !std::isfinite(pt.beat) || !std::isfinite(pt.value);
                         }), points.end());
            for (AutomationPoint& pt : points) {
                pt.beat = std::clamp(pt.beat, 0.0, p.length);
                pt.tension = std::isfinite(pt.tension) ? std::clamp(pt.tension, -1.0f, 1.0f) : 0.0f;
            }
            std::stable_sort(points.begin(), points.end(), [](const AutomationPoint& a, const AutomationPoint& b) noexcept { return a.beat < b.beat; });
            points.erase(std::unique(points.begin(), points.end(), [](const AutomationPoint& a, const AutomationPoint& b) noexcept { return a.beat == b.beat; }), points.end());
            p.points = std::move(points);
            return true;
        }
        return false;
    }
    // Changes where a pattern starts over. Points after the new end are dropped. Every item that uses it follows.
    bool setPatternLength(std::uint32_t id, double length) {
        if (!(length > 0.0) || !std::isfinite(length)) return false;
        for (AutomationPattern& p : patterns_) {
            if (p.id != id) continue;
            p.length = length;
            p.points.erase(std::remove_if(p.points.begin(), p.points.end(), [&](const AutomationPoint& pt) noexcept { return pt.beat > length; }),
                           p.points.end());
            return true;
        }
        return false;
    }
    // How many items use a pattern.
    [[nodiscard]] std::size_t patternUsers(std::uint32_t id) const noexcept {
        std::size_t n = 0;
        for (const AutomationItem& i : items_) if (i.pattern == id) ++n;
        return n;
    }
    // Puts an item on the lane; returns its index (the items stay sorted by start) or -1.
    int addItem(std::uint32_t pattern, double start, double length) {
        if (findPattern(pattern) == nullptr || !std::isfinite(start) || !(length > 0.0) || !std::isfinite(length)) return -1;
        start = std::max(0.0, start);
        const auto it = std::upper_bound(items_.begin(), items_.end(), start,
                                         [](double s, const AutomationItem& i) noexcept { return s < i.start; });
        const auto at = items_.insert(it, AutomationItem{pattern, start, length});
        return static_cast<int>(at - items_.begin());
    }
    // Takes an item off the lane; a pattern no item uses any more goes too.
    bool removeItem(std::size_t index) {
        if (index >= items_.size()) return false;
        items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(index));
        prunePatterns();
        return true;
    }
    // Moves an item; returns its new index (-1 when there is no such item).
    int moveItem(std::size_t index, double start) {
        if (index >= items_.size() || !std::isfinite(start)) return -1;
        const AutomationItem item = items_[index];
        items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(index));
        return addItem(item.pattern, start, item.length);
    }
    bool setItemLength(std::size_t index, double length) noexcept {
        if (index >= items_.size() || !(length > 0.0) || !std::isfinite(length)) return false;
        items_[index].length = length;
        return true;
    }
    // Where the item really ends: its length, or the start of the next item when that comes first.
    [[nodiscard]] double itemEnd(std::size_t index) const noexcept {
        if (index >= items_.size()) return 0.0;
        double end = items_[index].start + items_[index].length;
        if (index + 1 < items_.size()) end = std::min(end, items_[index + 1].start);
        return end;
    }
    // The item that plays at `beat`, or -1.
    [[nodiscard]] int itemIndexAt(double beat) const noexcept {
        if (items_.empty() || !(beat >= 0.0)) return -1;
        const auto it = std::upper_bound(items_.begin(), items_.end(), beat,
                                         [](double b, const AutomationItem& i) noexcept { return b < i.start; });
        if (it == items_.begin()) return -1;
        const std::size_t idx = static_cast<std::size_t>(it - items_.begin()) - 1;
        return beat < itemEnd(idx) ? static_cast<int>(idx) : -1;
    }
    [[nodiscard]] bool coveredByItem(double beat) const noexcept { return itemIndexAt(beat) >= 0; }
    // Takes off every item that plays anywhere in t0 .. t1 (a recording over them replaces them).
    void removeItemsOverlapping(double t0, double t1) {
        for (std::size_t i = items_.size(); i-- > 0;) {
            if (items_[i].start <= t1 && itemEnd(i) > t0) items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(i));
        }
        prunePatterns();
    }
    // A new item at `start` made from what the lane's own points do there: its pattern is that stretch of curve.
    // Returns the item's index, or -1. `edge` is the shape of the point the pattern starts with (Hold for a switch: its
    // value must step, never ramp).
    int makeItemFromCurve(double start, double length, AutomationShape edge = AutomationShape::Linear) {
        if (!(length > 0.0) || !std::isfinite(length) || !std::isfinite(start)) return -1;
        start = std::max(0.0, start);
        std::vector<AutomationPoint> pts;
        pts.push_back(AutomationPoint{0.0, baseValueAtBeat(start), edge, 0.0f});
        for (const AutomationPoint& p : points_) {
            if (p.beat > start && p.beat < start + length) pts.push_back(AutomationPoint{p.beat - start, p.value, p.shape, p.tension});
        }
        pts.push_back(AutomationPoint{length, baseValueAtBeat(start + length), AutomationShape::Linear, 0.0f});
        const std::uint32_t id = addPattern(length, std::move(pts));
        return id == 0 ? -1 : addItem(id, start, length);
    }
    // Gives an item a pattern of its own (a copy), so that changing it leaves the other items alone.
    bool makeItemUnique(std::size_t index) {
        if (index >= items_.size()) return false;
        const AutomationPattern* p = findPattern(items_[index].pattern);
        if (p == nullptr) return false;
        const std::uint32_t id = addPattern(p->length, p->points);   // (p may move: it is not used after this)
        if (id == 0) return false;
        items_[index].pattern = id;
        prunePatterns();
        return true;
    }

    // The value the lane's own points give at `beat`, items or not.
    [[nodiscard]] float baseValueAtBeat(double beat) const noexcept {
        if (points_.empty()) return defaultValue_;
        if (!(beat > points_.front().beat)) return points_.front().value;   // (also a NaN)
        if (beat >= points_.back().beat) return points_.back().value;

        const auto upper = std::upper_bound(
            points_.begin(), points_.end(), beat,
            [](double b, const AutomationPoint& pt) noexcept { return b < pt.beat; }
        );
        return interpolate(*(upper - 1), *upper, beat);
    }

    // Real-time safe read: no allocations or locks. Inside an item the item's pattern (starting over when it
    // ends); elsewhere the lane's own points: between two points the first point's shape decides; flat before
    // the first and after the last; the default value when there are no points.
    [[nodiscard]] float valueAtBeat(double beat) const noexcept {
        if (!items_.empty()) {
            const int ii = itemIndexAt(beat);
            if (ii >= 0) {
                const AutomationItem& item = items_[static_cast<std::size_t>(ii)];
                const AutomationPattern* p = findPattern(item.pattern);
                if (p != nullptr && p->length > 0.0 && !p->points.empty()) return valueIn(p->points, std::fmod(beat - item.start, p->length));
            }
        }
        return baseValueAtBeat(beat);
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
        if (!items_.empty() && framesPerBeat > 0.0) {   // (items: one lookup per sample)
            for (std::size_t i = 0; i < count; ++i) outValues[i] = valueAtBeat(static_cast<double>(startFrame + i) / framesPerBeat);
            return;
        }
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
    // A pattern's curve at a local beat: flat before the first point and after the last.
    [[nodiscard]] static float valueIn(const std::vector<AutomationPoint>& pts, double beat) noexcept {
        if (!(beat > pts.front().beat)) return pts.front().value;
        if (beat >= pts.back().beat) return pts.back().value;
        const auto upper = std::upper_bound(pts.begin(), pts.end(), beat,
                                            [](double b, const AutomationPoint& pt) noexcept { return b < pt.beat; });
        return interpolate(*(upper - 1), *upper, beat);
    }

    void prunePatterns() {
        patterns_.erase(std::remove_if(patterns_.begin(), patterns_.end(), [&](const AutomationPattern& p) {
                            for (const AutomationItem& i : items_) if (i.pattern == p.id) return false;
                            return true;
                        }), patterns_.end());
    }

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
    std::vector<AutomationPattern> patterns_;
    std::vector<AutomationItem> items_;   // sorted by start
};

#pragma once

#include <algorithm>
#include <cstddef>
#include <cmath>
#include <span>
#include <string>
#include <utility>
#include <vector>

struct AutomationPoint {
    std::size_t frame{0};
    float value{0.0f};
};

class AutomationLane {
public:
    explicit AutomationLane(std::string targetParam = {}, float defaultValue = 1.0f)
        : targetParam_(std::move(targetParam)),
          defaultValue_(defaultValue) {}

    void setTargetParam(std::string param) { targetParam_ = std::move(param); }
    [[nodiscard]] const std::string& targetParam() const noexcept { return targetParam_; }

    void setDefaultValue(float value) noexcept { defaultValue_ = value; }
    [[nodiscard]] float defaultValue() const noexcept { return defaultValue_; }

    void clear() noexcept { points_.clear(); }
    [[nodiscard]] bool empty() const noexcept { return points_.empty(); }
    [[nodiscard]] std::size_t size() const noexcept { return points_.size(); }
    [[nodiscard]] const std::vector<AutomationPoint>& points() const noexcept { return points_; }

    // Inserts or replaces a point at `frame` while keeping points sorted by frame.
    void addOrSetPoint(std::size_t frame, float value) {
        auto it = std::lower_bound(
            points_.begin(), points_.end(), frame,
            [](const AutomationPoint& pt, std::size_t f) noexcept { return pt.frame < f; }
        );

        if (it != points_.end() && it->frame == frame) {
            it->value = value;
        } else {
            points_.insert(it, AutomationPoint{.frame = frame, .value = value});
        }
    }

    bool removePointAt(std::size_t frame) {
        auto it = std::lower_bound(
            points_.begin(), points_.end(), frame,
            [](const AutomationPoint& pt, std::size_t f) noexcept { return pt.frame < f; }
        );
        if (it != points_.end() && it->frame == frame) {
            points_.erase(it);
            return true;
        }
        return false;
    }

    // Real-time safe read: no allocations or locks.
    [[nodiscard]] float valueAtFrame(std::size_t frame) const noexcept {
        if (points_.empty()) {
            return defaultValue_;
        }
        if (frame <= points_.front().frame) {
            return points_.front().value;
        }
        if (frame >= points_.back().frame) {
            return points_.back().value;
        }

        auto upper = std::upper_bound(
            points_.begin(), points_.end(), frame,
            [](std::size_t f, const AutomationPoint& pt) noexcept { return f < pt.frame; }
        );
        if (upper == points_.begin()) {
            return points_.front().value;
        }
        if (upper == points_.end()) {
            return points_.back().value;
        }

        const AutomationPoint& p1 = *upper;
        const AutomationPoint& p0 = *(upper - 1);
        if (p1.frame <= p0.frame) {
            return p1.value;
        }

        const double span = static_cast<double>(p1.frame - p0.frame);
        const double alpha = static_cast<double>(frame - p0.frame) / span;
        return static_cast<float>(
            static_cast<double>(p0.value) + alpha * static_cast<double>(p1.value - p0.value)
        );
    }

    // Fills `outValues` with per-sample interpolated values starting at `startFrame`.
    void evaluateBlock(std::size_t startFrame, std::size_t numFrames, std::span<float> outValues) const noexcept {
        const std::size_t count = std::min(numFrames, outValues.size());
        for (std::size_t i = 0; i < count; ++i) {
            outValues[i] = valueAtFrame(startFrame + i);
        }
    }

private:
    std::string targetParam_;
    float defaultValue_{1.0f};
    std::vector<AutomationPoint> points_;
};

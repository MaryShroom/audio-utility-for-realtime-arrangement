#pragma once

#include "AutomationLane.hpp"
#include "AutomationRecording.hpp"
#include "AutomationTarget.hpp"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

class Mixer;
class UndoStack;

// Recording a knob move into an automation lane. How it works:
//  - A lane is armed with its "R" button. While playing, the moment the hand moves that lane's knob the lane stops
//    driving it (touch detection, see Mixer::applyAutomation) and from then on, until playback stops, the audio
//    thread reports the knob's value once a block (latch).
//  - drain() (UI thread, every frame) collects those reports.
//  - finish() (UI thread, when playback has stopped) turns them into points and puts them into the lanes, replacing
//    what the lane had between the first and the last report. One undo step for everything that was recorded.
class AutomationRecorder {
public:
    // One recorded value: the song position in beats and the knob's value.
    using Sample = std::pair<double, float>;

    // UI thread. Takes what the audio thread reported since the last call.
    void drain(Mixer& mixer);
    [[nodiscard]] bool hasTakes() const noexcept { return !lanes_.empty(); }
    // UI thread, with playback stopped (call drain() first). Merges the takes into the lanes and makes one undo
    // step. Returns how many lanes changed. Takes of lanes that are gone (a project was opened, the lane was
    // removed) are dropped.
    std::size_t finish(Mixer& mixer, UndoStack& undo);
    void discard() noexcept { lanes_.clear(); }

    // The points a recorded take becomes. A switch keeps the moments the value changes (a staircase); a knob is
    // thinned so that the line stays within 0.4 % of the range of the recorded curve. Samples must be in beat order;
    // one that is not later than the one before it is skipped.
    [[nodiscard]] static std::vector<AutomationPoint> pointsFromTake(const std::vector<Sample>& take,
                                                                     const AutomationTargetInfo& info);
    // Puts the take into the lane: what the lane had from the take's first to its last beat is replaced.
    static void mergeTake(AutomationLane& lane, const std::vector<Sample>& take, const AutomationTargetInfo& info);

private:
    struct LaneTakes {
        std::uint16_t owner{0};
        std::uint32_t laneId{0};
        std::vector<std::vector<Sample>> takes;   // a jump backwards (a loop) or far forwards (a seek) starts a new one
    };
    std::vector<LaneTakes> lanes_;
};

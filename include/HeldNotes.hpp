#pragma once

// Which notes are held on which MIDI track, and by whom (the computer keyboard or a controller).
// UI thread only. A second note-on for a pitch a track already holds is refused, so no track plays it twice.

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

class HeldNotes {
public:
    static constexpr std::uint32_t kNone = 0;
    static constexpr std::uint32_t kUnknown = 0xFFFF;     // a controller whose port is not known
    static constexpr std::uint32_t kKeyboard = 0x10000;   // the computer keyboard

    // `holder` starts `pitch` on `track`. False when the track already holds that pitch.
    bool press(std::size_t track, int pitch, std::uint32_t holder) {
        if (pitch < 0 || pitch > 127) return false;
        if (held_.size() <= track) held_.resize(track + 1);
        std::uint32_t& h = held_[track][static_cast<std::size_t>(pitch)];
        if (h != kNone) return false;
        h = holder;
        return true;
    }

    // Lets go of `pitch` on every track where `match(holder)` is true; calls `ended(track)` for each.
    template <class Match, class Ended>
    void release(int pitch, Match match, Ended ended) {
        if (pitch < 0 || pitch > 127) return;
        for (std::size_t t = 0; t < held_.size(); ++t) {
            std::uint32_t& h = held_[t][static_cast<std::size_t>(pitch)];
            if (h == kNone || !match(h)) continue;
            h = kNone;
            ended(t);
        }
    }

    // Lets go of every held note whose holder matches; calls `ended(track, pitch)` for each.
    template <class Match, class Ended>
    void releaseWhere(Match match, Ended ended) {
        for (std::size_t t = 0; t < held_.size(); ++t) {
            for (std::size_t p = 0; p < 128; ++p) {
                std::uint32_t& h = held_[t][p];
                if (h == kNone || !match(h)) continue;
                h = kNone;
                ended(t, static_cast<int>(p));
            }
        }
    }

    [[nodiscard]] bool holds(std::size_t track, int pitch) const noexcept {
        return track < held_.size() && pitch >= 0 && pitch < 128 && held_[track][static_cast<std::size_t>(pitch)] != kNone;
    }

private:
    std::vector<std::array<std::uint32_t, 128>> held_;
};

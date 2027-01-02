#pragma once

// Which notes are held on which MIDI track, and by whom (the computer keyboard or controllers).
// UI thread only. A pitch plays once per track: a second holder of a pitch the track already plays joins it, and the
// note ends when the last holder lets go.

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

class HeldNotes {
public:
    static constexpr std::uint32_t kNone = 0;
    static constexpr std::uint32_t kUnknown = 0xFFFF;     // a controller whose port is not known
    static constexpr std::uint32_t kKeyboard = 0x10000;   // the computer keyboard
    static constexpr std::size_t kMaxHolders = 4;         // holders of one pitch on one track

    enum class Press {
        Refused,   // that holder holds the pitch already (or the pitch / holders are out of range): nothing to do
        Started,   // nobody held it: the note must start
        Joined,    // someone else holds it and it plays: only remember this holder, start nothing
    };

    // `holder` presses `pitch` on `track`.
    Press press(std::size_t track, int pitch, std::uint32_t holder) {
        if (pitch < 0 || pitch > 127 || holder == kNone) return Press::Refused;
        if (held_.size() <= track) held_.resize(track + 1);
        Holders& hs = held_[track][static_cast<std::size_t>(pitch)];
        std::size_t free = kMaxHolders;
        bool any = false;
        for (std::size_t i = 0; i < kMaxHolders; ++i) {
            if (hs[i] == holder) return Press::Refused;
            if (hs[i] == kNone) { if (free == kMaxHolders) free = i; }
            else any = true;
        }
        if (free == kMaxHolders) return Press::Refused;
        hs[free] = holder;
        return any ? Press::Joined : Press::Started;
    }

    // Lets go of `pitch` for every holder on every track where `match(holder)` is true. `ended(track)` is called for each
    // track where that was the last holder (the note ends); a note that someone else still holds goes on.
    template <class Match, class Ended>
    void release(int pitch, Match match, Ended ended) {
        if (pitch < 0 || pitch > 127) return;
        for (std::size_t t = 0; t < held_.size(); ++t) {
            if (drop(held_[t][static_cast<std::size_t>(pitch)], match)) ended(t);
        }
    }

    // Lets go of every held note for the holders that match; calls `ended(track, pitch)` for each note that has no holder left.
    template <class Match, class Ended>
    void releaseWhere(Match match, Ended ended) {
        for (std::size_t t = 0; t < held_.size(); ++t) {
            for (std::size_t p = 0; p < 128; ++p) {
                if (drop(held_[t][p], match)) ended(t, static_cast<int>(p));
            }
        }
    }

    [[nodiscard]] bool holds(std::size_t track, int pitch) const noexcept {
        if (track >= held_.size() || pitch < 0 || pitch > 127) return false;
        for (const std::uint32_t h : held_[track][static_cast<std::size_t>(pitch)]) if (h != kNone) return true;
        return false;
    }

private:
    using Holders = std::array<std::uint32_t, kMaxHolders>;

    // Removes the matching holders; true when there were some and none is left.
    template <class Match>
    static bool drop(Holders& hs, Match& match) {
        bool removed = false;
        bool left = false;
        for (std::uint32_t& h : hs) {
            if (h == kNone) continue;
            if (match(h)) { h = kNone; removed = true; }
            else left = true;
        }
        return removed && !left;
    }

    std::vector<std::array<Holders, 128>> held_;
};

#pragma once

#include "AutomationLane.hpp"
#include "AutomationTarget.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

// All the automation lanes of one track (or one return bus), handed to the audio thread as a snapshot that
// never changes once it is published. The UI thread replaces the whole set (publish); the audio thread reads
// it with forEach(). The same handshake as FxChain::remove(): the old set is freed only when the audio
// thread is not inside forEach().
class AutomationRig {
public:
    struct Entry {
        AutomationLane lane;
        AutomationTarget target;   // lane.target(), parsed once here so the audio thread does not parse
    };

    // What the audio thread remembers about one lane while the song plays (touch detection, see
    // Mixer::applyAutomation). Audio thread only.
    struct State {
        float last{0.0f};          // the value the knob had right after the lane wrote it
        bool written{false};       // the lane has written the knob since playback started
        bool overridden{false};    // somebody else moved the knob: the lane leaves it alone until the next play
    };

    AutomationRig() = default;
    AutomationRig(const AutomationRig&) = delete;
    AutomationRig& operator=(const AutomationRig&) = delete;
    ~AutomationRig() = default;

    // UI thread. Replaces all lanes. Waits (at most 250 ms) until the audio thread has let go of the old set;
    // if it never does, the old set is leaked on purpose instead of freed under it.
    void publish(std::vector<AutomationLane> lanes) {
        auto next = std::make_unique<Bank>();
        next->entries.reserve(lanes.size());
        next->states = std::make_unique<State[]>(lanes.size());
        next->handed = std::make_unique<std::atomic<bool>[]>(lanes.size());   // (all false)
        for (AutomationLane& lane : lanes) {
            AutomationTarget target = lane.target();
            next->entries.push_back(Entry{std::move(lane), std::move(target)});
        }
        const Bank* fresh = next->entries.empty() ? nullptr : next.get();
        live_.store(fresh, std::memory_order_seq_cst);
        using clock = std::chrono::steady_clock;
        const auto giveUp = clock::now() + std::chrono::milliseconds(250);
        while (busy_.load(std::memory_order_seq_cst)) {
            if (clock::now() > giveUp) {
                (void)owner_.release();
                owner_ = std::move(next);
                return;
            }
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
        owner_ = std::move(next);   // frees the old set
    }

    // UI thread. A copy of the lanes (for saving the project, for duplicating a track).
    [[nodiscard]] std::vector<AutomationLane> lanesCopy() const {
        std::vector<AutomationLane> out;
        if (owner_) {
            out.reserve(owner_->entries.size());
            for (const Entry& e : owner_->entries) out.push_back(e.lane);
        }
        return out;
    }
    [[nodiscard]] bool empty() const noexcept { return !owner_ || owner_->entries.empty(); }
    // UI thread. The lanes without copying them (for drawing every frame). Valid until the next publish.
    [[nodiscard]] const std::vector<Entry>& entries() const noexcept {
        static const std::vector<Entry> none;
        return owner_ ? owner_->entries : none;
    }

    // Audio thread. Calls fn(const Entry&, State&) for every lane. No allocation, no lock.
    template <class Fn>
    void forEach(Fn&& fn) const noexcept {
        busy_.store(true, std::memory_order_seq_cst);
        if (const Bank* bank = live_.load(std::memory_order_seq_cst)) {
            for (std::size_t i = 0; i < bank->entries.size(); ++i) {
                fn(bank->entries[i], bank->states[i]);
                bank->handed[i].store(bank->states[i].overridden, std::memory_order_relaxed);   // (for handOverrides)
            }
        }
        busy_.store(false, std::memory_order_seq_cst);
    }

    // Audio thread, when playback starts: every lane takes the knob over again, also one that was moved by hand.
    void restart() const noexcept {
        busy_.store(true, std::memory_order_seq_cst);
        if (const Bank* bank = live_.load(std::memory_order_seq_cst)) {
            for (std::size_t i = 0; i < bank->entries.size(); ++i) {
                bank->states[i] = State{};
                bank->handed[i].store(false, std::memory_order_relaxed);
            }
        }
        busy_.store(false, std::memory_order_seq_cst);
    }

    // UI thread. True when some lane that matches `pred(const Entry&)` has let go of its knob because a hand moved
    // it (until the next play). A lane in W mode does not count: there the hand has the knob on purpose.
    template <class Pred>
    bool handOverrides(Pred&& pred) const {
        if (!owner_) return false;
        for (std::size_t i = 0; i < owner_->entries.size(); ++i) {
            const Entry& e = owner_->entries[i];
            if (e.lane.recordMode() == AutomationRecordMode::Write) continue;
            if (owner_->handed[i].load(std::memory_order_relaxed) && pred(e)) return true;
        }
        return false;
    }

private:
    struct Bank {
        std::vector<Entry> entries;
        std::unique_ptr<State[]> states;   // one per entry
        std::unique_ptr<std::atomic<bool>[]> handed;   // a copy of states[i].overridden that the UI thread may read
    };
    std::atomic<const Bank*> live_{nullptr};   // what the audio thread reads (null = no lanes)
    std::unique_ptr<Bank> owner_;              // UI thread only
    mutable std::atomic<bool> busy_{false};    // the audio thread is inside forEach()
};

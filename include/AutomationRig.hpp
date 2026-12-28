#pragma once

#include "AutomationLane.hpp"
#include "AutomationTarget.hpp"

#include <atomic>
#include <chrono>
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

    AutomationRig() = default;
    AutomationRig(const AutomationRig&) = delete;
    AutomationRig& operator=(const AutomationRig&) = delete;
    ~AutomationRig() = default;

    // UI thread. Replaces all lanes. Waits (at most 250 ms) until the audio thread has let go of the old set;
    // if it never does, the old set is leaked on purpose instead of freed under it.
    void publish(std::vector<AutomationLane> lanes) {
        auto next = std::make_unique<Bank>();
        next->entries.reserve(lanes.size());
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

    // Audio thread. Calls fn(const Entry&) for every lane. No allocation, no lock.
    template <class Fn>
    void forEach(Fn&& fn) const noexcept {
        busy_.store(true, std::memory_order_seq_cst);
        if (const Bank* bank = live_.load(std::memory_order_seq_cst)) {
            for (const Entry& e : bank->entries) fn(e);
        }
        busy_.store(false, std::memory_order_seq_cst);
    }

private:
    struct Bank {
        std::vector<Entry> entries;
    };
    std::atomic<const Bank*> live_{nullptr};   // what the audio thread reads (null = no lanes)
    std::unique_ptr<Bank> owner_;              // UI thread only
    mutable std::atomic<bool> busy_{false};    // the audio thread is inside forEach()
};

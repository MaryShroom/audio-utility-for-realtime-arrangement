#include "Transport.hpp"

#include <algorithm>
#include <cmath>

void Transport::play() noexcept {
    state_.store(TransportState::Playing, std::memory_order_release);
}

void Transport::pause() noexcept {
    const TransportState current = state_.load(std::memory_order_acquire);
    if (current == TransportState::Playing) {
        state_.store(TransportState::Paused, std::memory_order_release);
    }
}

void Transport::stop() noexcept {
    state_.store(TransportState::Stopped, std::memory_order_release);
    positionFrames_.store(0, std::memory_order_release);
}

void Transport::seek(std::size_t frame) noexcept {
    positionFrames_.store(frame, std::memory_order_release);
}

std::size_t Transport::advance(std::size_t frames) noexcept {
    if (state_.load(std::memory_order_acquire) != TransportState::Playing) {
        return positionFrames_.load(std::memory_order_acquire);
    }

    const std::size_t current = positionFrames_.load(std::memory_order_acquire);
    const std::size_t next = current + frames;
    positionFrames_.store(next, std::memory_order_release);
    return current;
}

TransportState Transport::state() const noexcept {
    return state_.load(std::memory_order_acquire);
}

std::size_t Transport::positionFrames() const noexcept {
    return positionFrames_.load(std::memory_order_acquire);
}

bool Transport::isPlaying() const noexcept {
    return state() == TransportState::Playing;
}

double Transport::positionSeconds(unsigned int sampleRate) const noexcept {
    return framesToSeconds(positionFrames(), sampleRate);
}

void Transport::seekSeconds(double seconds, unsigned int sampleRate) noexcept {
    seek(secondsToFrames(seconds, sampleRate));
}

std::size_t Transport::secondsToFrames(double seconds, unsigned int sampleRate) noexcept {
    if (sampleRate == 0 || seconds <= 0.0 || !std::isfinite(seconds)) {
        return 0;
    }
    const double exactFrames = seconds * static_cast<double>(sampleRate);
    const double maxFrames = static_cast<double>(std::numeric_limits<std::size_t>::max());
    if (exactFrames >= maxFrames) {
        return std::numeric_limits<std::size_t>::max();
    }
    return static_cast<std::size_t>(std::llround(exactFrames));
}

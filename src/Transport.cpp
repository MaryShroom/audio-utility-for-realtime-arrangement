#include "Transport.hpp"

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

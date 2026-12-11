#include "ui/UiRenderer.hpp"
#include "ui/UiWindow.hpp"
#include "ui/QuadBatch.hpp"

#include <SDL2/SDL_opengl.h>

#include <algorithm>
#include <cmath>

namespace aura::ui {

namespace {

float sanitizePeak(float v) noexcept {
    if (!std::isfinite(v) || v <= 0.0f) return 0.0f;
    return std::min(v, 1.5f);
}

} // namespace

void UiRenderer::render(const UiWindow& window, const UiSnapshot& snapshot) noexcept {
    if (!window.isValid()) return;

    const int w = std::max(1, window.width());
    const int h = std::max(1, window.height());

    // Clear color subtly reflects transport state while keeping GPU/CPU work minimal.
    if (snapshot.playing) {
        glClearColor(0.09f, 0.13f, 0.12f, 1.0f);
    } else {
        glClearColor(0.10f, 0.11f, 0.13f, 1.0f);
    }

    glViewport(0, 0, w, h);
    glClear(GL_COLOR_BUFFER_BIT);

    // Draw UI
    quadBatch_.begin();
    transportIndicator_.render(quadBatch_, snapshot, w, h);

    quadBatch_.flush();

    // Track visible track/meter bounds from snapshot without allocating.
    const std::size_t count = std::min(snapshot.trackCount, kMaxSnapshotTracks);
    float maxPeak = 0.0f;
    for (std::size_t i = 0; i < count; ++i) {
        const float l = sanitizePeak(snapshot.tracks[i].peakLeft);
        const float r = sanitizePeak(snapshot.tracks[i].peakRight);
        maxPeak = std::max(maxPeak, std::max(l, r));
    }

    ++stats_.framesRendered;
    stats_.lastBpm = snapshot.bpm;
    stats_.lastSongPosBeats = snapshot.songPosBeats;
    stats_.lastBarNumber = snapshot.barNumber;
    stats_.lastPlaying = snapshot.playing;
    stats_.lastTrackCount = count;
    (void)maxPeak;
}

} // namespace aura::ui

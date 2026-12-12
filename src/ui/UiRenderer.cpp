#include "ui/UiRenderer.hpp"
#include "ui/UiWindow.hpp"
#include "ui/Layout2D.hpp"

#include <SDL2/SDL_opengl.h>
#include <SDL2/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace aura::ui {

namespace {

float sanitizePeak(float v) noexcept {
    if (!std::isfinite(v) || v <= 0.0f) return 0.0f;
    return std::min(v, 1.5f);
}

template <typename FnPtr>
bool loadGlFunc(FnPtr& outFn, const char* name) noexcept {
    void* ptr = SDL_GL_GetProcAddress(name);
    if (!ptr) return false;
    outFn = reinterpret_cast<FnPtr>(ptr);
    return true;
}

struct ScissorProcs {
    ScissorGuard::GlEnableFn glEnable{nullptr};
    ScissorGuard::GlDisableFn glDisable{nullptr};
    ScissorGuard::GlScissorFn glScissor{nullptr};

    [[nodiscard]] bool valid() const noexcept {
        return glEnable && glDisable && glScissor;
    }
};

bool loadScissorProcs(ScissorProcs& procs) noexcept {
    bool ok = true;
    ok = ok && loadGlFunc(procs.glEnable, "glEnable");
    ok = ok && loadGlFunc(procs.glDisable, "glDisable");
    ok = ok && loadGlFunc(procs.glScissor, "glScissor");
    return ok && procs.valid();
}

} // namespace

void UiRenderer::render(
    const UiWindow& window,
    const UiSnapshot& snapshot,
    const MouseInputState& mouse
    ) noexcept {
    if (!window.isValid()) return;

    const int w = std::max(1, window.drawableWidth());
    const int h = std::max(1, window.drawableHeight());

    // Clear color subtly reflects transport state while keeping GPU/CPU work minimal.
    if (snapshot.playing) {
        glClearColor(0.09f, 0.13f, 0.12f, 1.0f);
    } else {
        glClearColor(0.10f, 0.11f, 0.13f, 1.0f);
    }

    glViewport(0, 0, w, h);
    glClear(GL_COLOR_BUFFER_BIT);

    const MainLayout layout = computeMainLayout(w, h, /*allowMixer=*/true);

    // Transport bar
    quadBatch_.begin();
    transportIndicator_.render(quadBatch_, snapshot, layout.transport, w, h);

    quadBatch_.flush();

    ScissorProcs scissor{};
    const bool hasScissor = loadScissorProcs(scissor);
    const auto enableFn = hasScissor ? scissor.glEnable : nullptr;
    const auto disableFn = hasScissor ? scissor.glDisable : nullptr;
    const auto scissorFn = hasScissor ? scissor.glScissor : nullptr;

    // Timeline workspace
    timelineWidget_.render(
        quadBatch_,
        snapshot,
        mouse,
        layout.timeline,
        w,
        h,
        enableFn,
        disableFn,
        scissorFn
    );

    // Bottom Mixer
    if (layout.mixerVisible) {
        mixerWidget_.render(
            quadBatch_,
            snapshot,
            layout.mixer,
            w,
            h,
            enableFn,
            disableFn,
            scissorFn
        );
    }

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

#include "ui/UiRenderer.hpp"
#include "ui/UiWindow.hpp"
#include "ui/QuadBatch.hpp"
#include "ui/Layout2D.hpp"

#include <SDL2/SDL_opengl.h>
#include <SDL2/SDL.h>

#include <algorithm>
#include <cmath>

namespace aura::ui {

namespace {

float sanitizePeak(float v) noexcept {
    if (!std::isfinite(v) || v <= 0.0f) return 0.0f;
    return std::min(v, 1.5f);
}

} // namespace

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

    const MainLayout layout = computeMainLayout(w, h, /*allowMixer=*/true);

    // 1. Transport bar (unclipped within main window)
    quadBatch_.begin();
    transportIndicator_.render(quadBatch_, snapshot, layout.transport, w, h);

    quadBatch_.flush();

    ScissorProcs scissor{};
    const bool hasScissor = loadScissorProcs(scissor);

    // 2. Central timeline workspace inside scissor clip region
    if (layout.timeline.w > 0.0f && layout.timeline.h > 0.0f) {
        if (hasScissor) {
            const ScissorGuard guard(
                quadBatch_,
                layout.timeline,
                w,
                h,
                scissor.glEnable,
                scissor.glDisable,
                scissor.glScissor
            );
            quadBatch_.begin();
            addRectPx(quadBatch_, layout.timeline, w, h, 0.13f, 0.15f, 0.18f);

            // Sample track lane strip inside timeline (clipped if scrolled or resized small)
            const float laneH = 28.0f;
            const float laneGap = 4.0f;
            if (layout.timeline.h > laneH + 8.0f) {
                addRectPx(
                    quadBatch_,
                    RectPx{layout.timeline.x + 8.0f, layout.timeline.y + 8.0f, layout.timeline.w - 16.0f, laneH},
                    w,
                    h,
                    0.19f,
                    0.22f,
                    0.27f
                );
                addRectPx(
                    quadBatch_,
                    RectPx{
                        layout.timeline.x + 8.0f,
                        layout.timeline.y + 8.0f + laneH + laneGap,
                        layout.timeline.w - 16.0f,
                        laneH
                    },
                    w,
                    h,
                    0.17f,
                    0.20f,
                    0.25f
                );
            }
        } else {
            quadBatch_.begin();
            addRectPx(quadBatch_, layout.timeline, w, h, 0.13f, 0.15f, 0.18f);
            quadBatch_.flush();
        }
    }

    // 3. Docked bottom mixer strip inside scissor clip region (collapses when height is tight)
    if (layout.mixerVisible && layout.mixer.w > 0.0f && layout.mixer.h > 0.0f) {
        if (hasScissor) {
            const ScissorGuard guard(
                quadBatch_,
                layout.mixer,
                w,
                h,
                scissor.glEnable,
                scissor.glDisable,
                scissor.glScissor
            );
            quadBatch_.begin();
            addRectPx(quadBatch_, layout.mixer, w, h, 0.12f, 0.13f, 0.16f);
        } else {
            quadBatch_.begin();
            addRectPx(quadBatch_, layout.mixer, w, h, 0.12f, 0.13f, 0.16f);
            quadBatch_.flush();
        }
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

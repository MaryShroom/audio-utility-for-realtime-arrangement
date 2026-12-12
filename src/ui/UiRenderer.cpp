#include "ui/UiRenderer.hpp"
#include "ui/UiWindow.hpp"
#include "ui/QuadBatch.hpp"
#include "ui/Layout2D.hpp"

#include <SDL2/SDL_opengl.h>
#include <SDL2/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace aura::ui {

namespace {

float sanitizePeak(float v) noexcept {
    if (!std::isfinite(v) || v <= 0.0f) return 0.0f;
    return std::min(v, 1.5f);
}

void setVerticalMeterColor(float peak, float& r, float& g, float& b) noexcept {
    if (peak >= 0.90f) {
        r = 0.78f; g = 0.22f; b = 0.20f; // Near clip / 0 dBFS
    } else if (peak >= 0.70f) {
        r = 0.84f; g = 0.62f; b = 0.14f; // Hot zone
    } else {
        r = 0.24f; g = 0.58f; b = 0.38f; // Nominal zone
    }
}

void drawVerticalMeterBar(
    QuadBatch& batch,
    RectPx barRect,
    float peak,
    int viewportW,
    int viewportH
) noexcept {
    if (barRect.w <= 1.0f || barRect.h <= 1.0f) return;

    addRectPxSafe(batch, barRect, viewportW, viewportH, 0.18f, 0.19f, 0.22f, 2);

    const float clamped = std::clamp(sanitizePeak(peak), 0.0f, 1.0f);
    const float fillH = barRect.h * clamped;
    if (fillH > 0.5f) {
        float r = 0.24f;
        float g = 0.58f;
        float b = 0.38f;
        setVerticalMeterColor(clamped, r, g, b);

        const RectPx fillRect{
            barRect.x,
            barRect.y + (barRect.h - fillH),
            barRect.w,
            fillH
        };
        addRectPxSafe(batch, fillRect, viewportW, viewportH, r, g, b, 1);
    }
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

void UiRenderer::render(
        const UiWindow& window,
        const UiSnapshot& snapshot,
        const MouseInputState& mouse
    ) noexcept {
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
        drawClippedRegion(
            quadBatch_,
            layout.timeline,
            w,
            h,
            hasScissor ? scissor.glEnable : nullptr,
            hasScissor ? scissor.glDisable : nullptr,
            hasScissor ? scissor.glScissor : nullptr,
            [&](QuadBatch& batch) {
                addRectPxSafe(batch, layout.timeline, w, h, 0.13f, 0.15f, 0.18f);

                const float laneH = 28.0f;
                if (layout.timeline.h > laneH + 8.0f) {
                    const RectPx scrubStrip{
                        layout.timeline.x + 8.0f,
                        layout.timeline.y + 8.0f,
                        std::max(0.0f, layout.timeline.w - 16.0f),
                        18.0f
                    };
                    const float stripShade = mouse.scrubbingTimeline ? 0.34f
                        : (pointInRect(scrubStrip, mouse.x, mouse.y) ? 0.27f : 0.21f);
                    addRectPxSafe(batch, scrubStrip, w, h, stripShade, stripShade, stripShade + 0.03f);

                    constexpr double kBeatsPerPixel = 0.05; // matches main.cpp scrub scaling (20 px per beat)
                    const double pxPerBeat = 1.0 / kBeatsPerPixel;
                    const float playheadRelX = static_cast<float>(std::max(0.0, snapshot.songPosBeats) * pxPerBeat);
                    const float maxRelX = std::max(0.0f, scrubStrip.w - 2.0f);
                    const float playheadX = scrubStrip.x + std::clamp(playheadRelX, 0.0f, maxRelX);

                    addRectPxSafe(
                        batch,
                        RectPx{playheadX, layout.timeline.y + 4.0f, 2.0f, std::max(0.0f, layout.timeline.h - 8.0f)},
                        w,
                        h,
                        mouse.scrubbingTimeline ? 0.95f : 0.85f,
                        mouse.scrubbingTimeline ? 0.55f : 0.78f,
                        mouse.scrubbingTimeline ? 0.20f : 0.30f
                    );
                }
            }
        );
    }

    // 3. Docked bottom mixer strip inside scissor clip region (collapses when height is tight)
    if (layout.mixerVisible && layout.mixer.w > 0.0f && layout.mixer.h > 0.0f) {
        const std::size_t visibleTracks = std::min(snapshot.trackCount, kMaxSnapshotTracks);
        drawClippedRegion(
            quadBatch_,
            layout.mixer,
            w,
            h,
            hasScissor ? scissor.glEnable : nullptr,
            hasScissor ? scissor.glDisable : nullptr,
            hasScissor ? scissor.glScissor : nullptr,
            [&](QuadBatch& batch) noexcept {
                addRectPxSafe(batch, layout.mixer, w, h, 0.12f, 0.13f, 0.16f);
                if (visibleTracks == 0 || layout.mixer.w <= 8.0f || layout.mixer.h <= 12.0f) return;

                const float padX = 6.0f;
                const float padY = 6.0f;
                const float stripGap = 4.0f;
                const float usableW = std::max(0.0f, layout.mixer.w - 2.0f * padX);
                const float usableH = std::max(0.0f, layout.mixer.h - 2.0f * padY);
                const float totalGaps = stripGap * static_cast<float>(visibleTracks - 1);
                const float stripW = usableW > totalGaps
                    ? (usableW - totalGaps) / static_cast<float>(visibleTracks)
                    : 0.0f;

                if (stripW >= 6.0f && usableH > 4.0f) {
                    const float chGap = 2.0f;
                    const float chW = std::max(1.0f, (stripW - chGap) * 0.5f);
                    const float meterY = layout.mixer.y + padY;

                    for (std::size_t i = 0; i < visibleTracks; ++i) {
                        const float stripX = layout.mixer.x + padX + static_cast<float>(i) * (stripW + stripGap);
                        drawVerticalMeterBar(
                            batch,
                            RectPx{stripX, meterY, chW, usableH},
                            snapshot.tracks[i].peakLeft,
                            w,
                            h
                        );
                        drawVerticalMeterBar(
                            batch,
                            RectPx{stripX + chW + chGap, meterY, chW, usableH},
                            snapshot.tracks[i].peakRight,
                            w,
                            h
                        );
                    }
                }
            }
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

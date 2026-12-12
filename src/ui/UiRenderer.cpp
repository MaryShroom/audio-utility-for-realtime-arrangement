#include "ui/UiRenderer.hpp"
#include "ui/UiWindow.hpp"
#include "ui/Layout2D.hpp"
#include "ui/FontAtlas.hpp"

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

void emitTextPx(
    QuadBatch& batch,
    const FontAtlas& atlas,
    const char* text,
    float penX,
    float baselineY,
    int viewportW,
    int viewportH,
    float r,
    float g,
    float b,
    std::vector<GlyphQuadPx>& scratch
) noexcept {
    if (!atlas.isValid() || !text || text[0] == '\0') return;

    scratch.clear();
    atlas.buildQuads(text, penX, baselineY, scratch);

    for (const GlyphQuadPx& q : scratch) {
        const RectPx clamped = sanitizeRectPx(q.rect, viewportW, viewportH);
        if (clamped.w <= 0.0f || clamped.h <= 0.0f) continue;

        const RectNdc ndc = toNdc(clamped, viewportW, viewportH);
        batch.addTexturedQuad(
            ndc.left,
            ndc.bottom,
            ndc.right,
            ndc.top,
            q.u0,
            q.v0,
            q.u1,
            q.v1,
            r,
            g,
            b,
            static_cast<GLuint>(atlas.textureId())
        );
    }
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

    if (!fontBakeAttempted_) {
        fontBakeAttempted_ = true;
        const char* candidates[] = {
            "assets/fonts/Inter-Regular.ttf",
            "assets/fonts/DejaVuSans.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            "/usr/share/fonts/TTF/DejaVuSans.ttf"
        };
        for (const char* path : candidates) {
            if (fontAtlas_.bakeFromFile(path, 15.0f, 512, 512)) {
                break;
            }
        }
    }

    char statusBuf[96]{};
    std::snprintf(
        statusBuf,
        sizeof(statusBuf),
        "%s | BAR %d | %.1f BPM",
        snapshot.playing ? "PLAY" : "STOP",
        snapshot.barNumber,
        snapshot.bpm
    );

    // Transport bar
    quadBatch_.begin();
    transportIndicator_.render(quadBatch_, snapshot, layout.transport, w, h);

    emitRectOutlinePx(
        quadBatch_,
        layout.transport,
        w,
        h,
        1.0f,
        0.26f, 0.30f, 0.36f
    );

    emitTextPx(
        quadBatch_,
        fontAtlas_,
        statusBuf,
        layout.transport.x + 12.0f,
        layout.transport.y + layout.transport.h * 0.5f + fontAtlas_.ascent() * 0.4f,
        w,
        h,
        0.92f,
        0.94f,
        0.96f,
        glyphScratch_
    );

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

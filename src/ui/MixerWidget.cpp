#include "ui/MixerWidget.hpp"
#include "ui/QuadBatch.hpp"
#include "ui/Layout2D.hpp"
#include "ui/AuraTheme.hpp"
#include "Mixer.hpp"
#include "AudioEngine.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace aura::ui {

namespace {

constexpr float kMaxMasterGain = 1.5f;

float sanitizePeak(float v) noexcept {
    if (!std::isfinite(v) || v <= 0.0f) return 0.0f;
    return std::min(v, 1.5f);
}

float sanitize01(float v) noexcept {
    if (!std::isfinite(v) || v <= 0.0f) return 0.0f;
    return std::min(v, 1.0f);
}

float sanitizePan(float p) noexcept {
    if (!std::isfinite(p)) return 0.0f;
    return std::clamp(p, -1.0f, 1.0f);
}

void drawCenteredText(
    QuadBatch& batch,
    const FontAtlas& font,
    const char* text,
    RectPx box,
    int vw,
    int vh,
    ColorRgb color,
    std::vector<GlyphQuadPx>& scratch
) noexcept {
    if (!text || text[0] == '\0' || box.w <= 0.0f || box.h <= 0.0f) return;
    const float textW = font.measureTextWidth(text);
    const float lineH = font.ascent() - font.descent();
    const float x = std::floor(box.x + (box.w - textW) * 0.5f);
    const float top = std::floor(box.y + (box.h - lineH) * 0.5f);
    emitTextPx(
        batch,
        font,
        text,
        x,
        top + font.ascent(),
        vw,
        vh,
        color.r,
        color.g,
        color.b,
        scratch,
        &box
    );
}

void drawBox(
    QuadBatch& batch,
    RectPx r,
    int vw,
    int vh,
    ColorRgb fill = theme::kPaper,
    ColorRgb border = theme::kInk
) noexcept {
    if (r.w <= 0.0f || r.h <= 0.0f) return;
    addRectPxSafe(batch, r, vw, vh, fill.r, fill.g, fill.b, 2);
    emitRectOutlinePx(batch, r, vw, vh, 1.0f, border.r, border.g, border.b);
}

void drawVerticalMeter(
    QuadBatch& batch,
    RectPx r,
    float level,
    int vw,
    int vh
) noexcept {
    if (r.w <= 1.0f || r.h <= 1.0f) return;
    const float clamped = sanitize01(sanitizePeak(level));
    const ColorRgb fillCol = clamped > 0.9f ? theme::kLoud : theme::kShade;

    addRectPxSafe(batch, r, vw, vh, theme::kPaper.r, theme::kPaper.g, theme::kPaper.b, 2);
    if (clamped > 0.0f) {
        const float fillH = r.h * clamped;
        addRectPxSafe(
            batch,
            RectPx{r.x, r.y + (r.h - fillH), r.w, fillH},
            vw,
            vh,
            fillCol.r,
            fillCol.g,
            fillCol.b,
            1
        );
    }
    emitRectOutlinePx(batch, r, vw, vh, 1.0f, theme::kInk.r, theme::kInk.g, theme::kInk.b);
}

void drawVerticalFader(
    QuadBatch& batch,
    RectPx trackRect,
    float normValue,
    int vw,
    int vh
) noexcept {
    if (trackRect.w <= 2.0f || trackRect.h <= 4.0f) return;
    const float shown = sanitize01(normValue);
    const float cx = trackRect.x + trackRect.w * 0.5f;
    const float thumbY = trackRect.y + (1.0f - shown) * trackRect.h;

    // Slot track
    addRectPxSafe(
        batch,
        RectPx{cx - 2.0f, trackRect.y, 4.0f, trackRect.h},
        vw,
        vh,
        theme::kPaper.r,
        theme::kPaper.g,
        theme::kPaper.b,
        2
    );
    emitRectOutlinePx(
        batch,
        RectPx{cx - 2.0f, trackRect.y, 4.0f, trackRect.h},
        vw,
        vh,
        1.0f,
        theme::kInk.r,
        theme::kInk.g,
        theme::kInk.b
    );

    // Thumb cap + center tick (matches AuraUi 16x18 fader cap)
    const RectPx thumb{cx - 8.0f, thumbY - 9.0f, 16.0f, 18.0f};
    addRectPxSafe(batch, thumb, vw, vh, theme::kPaper.r, theme::kPaper.g, theme::kPaper.b, 1);
    emitRectOutlinePx(batch, thumb, vw, vh, 1.0f, theme::kInk.r, theme::kInk.g, theme::kInk.b);
    addRectPxSafe(
        batch,
        RectPx{cx - 6.0f, thumbY - 1.0f, 12.0f, 2.0f},
        vw,
        vh,
        theme::kInk.r,
        theme::kInk.g,
        theme::kInk.b,
        0
    );
}

void drawToggleBox(
    QuadBatch& batch,
    const FontAtlas& font,
    const char* label,
    RectPx r,
    bool active,
    int vw,
    int vh,
    std::vector<GlyphQuadPx>& scratch
) noexcept {
    if (r.w <= 0.0f || r.h <= 0.0f) return;
    const ColorRgb fill = active ? theme::kGrid : theme::kPaper;
    addRectPxSafe(batch, r, vw, vh, fill.r, fill.g, fill.b, 1);
    emitRectOutlinePx(batch, r, vw, vh, 1.0f, theme::kInk.r, theme::kInk.g, theme::kInk.b);
    drawCenteredText(batch, font, label, r, vw, vh, theme::kInk, scratch);
}

void drawPanDial(
    QuadBatch& batch,
    float cx,
    float cy,
    float pan,
    int vw,
    int vh
) noexcept {
    const float clampedPan = sanitizePan(pan);
    const RectPx dialBox{cx - 13.0f, cy - 13.0f, 26.0f, 26.0f};
    addRectPxSafe(batch, dialBox, vw, vh, theme::kPaper.r, theme::kPaper.g, theme::kPaper.b, 1);
    emitRectOutlinePx(batch, dialBox, vw, vh, 1.0f, theme::kInk.r, theme::kInk.g, theme::kInk.b);

    // Pointer indicator offset from center along pan angle
    const float angle = clampedPan * 2.4f;
    const float tipX = cx + std::sin(angle) * 10.0f;
    const float tipY = cy - std::cos(angle) * 10.0f;
    const float minX = std::min(cx, tipX) - 1.0f;
    const float minY = std::min(cy, tipY) - 1.0f;
    const float spanW = std::max(2.0f, std::fabs(tipX - cx) + 2.0f);
    const float spanH = std::max(2.0f, std::fabs(tipY - cy) + 2.0f);
    addRectPxSafe(
        batch,
        RectPx{minX, minY, spanW, spanH},
        vw,
        vh,
        theme::kInk.r,
        theme::kInk.g,
        theme::kInk.b,
        0
    );
}

void drawStripBasics(
    QuadBatch& batch,
    const FontAtlas& font,
    const char* title,
    RectPx stripRect,
    float leftPeak,
    float rightPeak,
    float normGain,
    int vw,
    int vh,
    std::vector<GlyphQuadPx>& scratch
) noexcept {
    // Header divider line at y + 20 (matches AuraUi drawStripBasics)
    const RectPx headerBox{stripRect.x, stripRect.y, stripRect.w, 20.0f};
    drawCenteredText(batch, font, title, headerBox, vw, vh, theme::kInk, scratch);

    addRectPxSafe(
        batch,
        RectPx{stripRect.x, stripRect.y + 20.0f, stripRect.w, 1.0f},
        vw,
        vh,
        theme::kInk.r,
        theme::kInk.g,
        theme::kInk.b,
        1
    );

    const float top = stripRect.y + 28.0f;
    const float bottom = stripRect.y + stripRect.h - 10.0f;
    if (bottom > top + 8.0f) {
        drawVerticalMeter(batch, RectPx{stripRect.x + 8.0f, top, 9.0f, bottom - top}, leftPeak, vw, vh);
        drawVerticalMeter(batch, RectPx{stripRect.x + 21.0f, top, 9.0f, bottom - top}, rightPeak, vw, vh);
        if (bottom - top > 14.0f) {
            drawVerticalFader(
                batch,
                RectPx{stripRect.x + stripRect.w - 36.0f, top + 6.0f, 24.0f, bottom - top - 12.0f},
                normGain,
                vw,
                vh
            );
        }
    }
}

} // namespace

void MixerWidget::render(
    QuadBatch& batch,
    const UiSnapshot& snapshot,
    const FontAtlas& font,
    std::vector<GlyphQuadPx>& glyphScratch,
    RectPx bounds,
    int viewportW,
    int viewportH,
    ScissorGuard::GlEnableFn glEnableFn,
    ScissorGuard::GlDisableFn glDisableFn,
    ScissorGuard::GlScissorFn glScissorFn
) const noexcept {
    if (viewportW <= 0 || viewportH <= 0 || bounds.w <= 0.0f || bounds.h <= 0.0f) return;

    const std::size_t visibleTracks = std::min(snapshot.trackCount, kMaxSnapshotTracks);

    drawClippedRegion(
        batch,
        bounds,
        viewportW,
        viewportH,
        glEnableFn,
        glDisableFn,
        glScissorFn,
        [&](QuadBatch& clippedBatch) noexcept {
            const float masterW = std::min(theme::kMasterW, std::max(0.0f, bounds.w));
            const float gapW = (bounds.w > masterW + theme::kPad) ? theme::kPad : 0.0f;
            const float tracksW = std::max(0.0f, bounds.w - masterW - gapW);

            // Left track strips container
            if (tracksW > 1.0f) {
                const RectPx tracksBox{bounds.x, bounds.y, tracksW, bounds.h};
                drawBox(clippedBatch, tracksBox, viewportW, viewportH);

                for (std::size_t i = 0; i < visibleTracks; ++i) {
                    const float stripX = bounds.x + static_cast<float>(i) * theme::kStripW;
                    if (stripX >= bounds.x + tracksW) break;
                    const float actualW = std::min(theme::kStripW, bounds.x + tracksW - stripX);
                    const RectPx stripRect{stripX, bounds.y, actualW, bounds.h};

                    const auto& tr = snapshot.tracks[i];
                    const char* trackTitle = tr.name[0] != '\0' ? tr.name : "TRACK";
                    drawStripBasics(
                        clippedBatch,
                        font,
                        trackTitle,
                        stripRect,
                        tr.peakLeft,
                        tr.peakRight,
                        sanitize01(tr.gain),
                        viewportW,
                        viewportH,
                        glyphScratch
                    );

                    drawPanDial(clippedBatch, stripX + 50.0f, bounds.y + 42.0f, tr.pan, viewportW, viewportH);

                    const float bottom = bounds.y + bounds.h - 10.0f;
                    drawToggleBox(
                        clippedBatch,
                        font,
                        "M",
                        RectPx{stripX + 41.0f, bottom - 40.0f, 18.0f, 18.0f},
                        tr.muted,
                        viewportW,
                        viewportH,
                        glyphScratch
                    );
                    drawToggleBox(
                        clippedBatch,
                        font,
                        "S",
                        RectPx{stripX + 41.0f, bottom - 19.0f, 18.0f, 18.0f},
                        tr.solo,
                        viewportW,
                        viewportH,
                        glyphScratch
                    );

                    // Strip separator on the right
                    addRectPxSafe(
                        clippedBatch,
                        RectPx{stripX + actualW, bounds.y, 1.0f, bounds.h},
                        viewportW,
                        viewportH,
                        theme::kInk.r,
                        theme::kInk.g,
                        theme::kInk.b,
                        1
                    );
                }
            }

            // Right MASTER strip
            if (masterW > 1.0f) {
                const float masterX = bounds.x + tracksW + gapW;
                const RectPx masterBox{masterX, bounds.y, masterW, bounds.h};
                drawBox(clippedBatch, masterBox, viewportW, viewportH);

                const float normMasterGain = sanitize01(snapshot.masterGain / kMaxMasterGain);
                drawStripBasics(
                    clippedBatch,
                    font,
                    "MASTER",
                    masterBox,
                    snapshot.masterPeakLeft,
                    snapshot.masterPeakRight,
                    normMasterGain,
                    viewportW,
                    viewportH,
                    glyphScratch
                );
            }
        }
    );
}

void MixerWidget::update(
    MixerState& state,
    const MouseInputState& mouse,
    RectPx bounds,
    Mixer& mixer,
    AudioEngine& engine
) noexcept {
    const bool justPressed = mouse.leftPressed || (!state.prevLeftDown && mouse.leftDown);
    state.prevLeftDown = mouse.leftDown;

    if (!mouse.leftDown || mouse.leftReleased) {
        state.drag = MixerState::Drag::None;
    }

    if (bounds.w <= 0.0f || bounds.h <= 0.0f) return;

    const float masterW = std::min(theme::kMasterW, std::max(0.0f, bounds.w));
    const float gapW = (bounds.w > masterW + theme::kPad) ? theme::kPad : 0.0f;
    const float tracksW = std::max(0.0f, bounds.w - masterW - gapW);
    const float top = bounds.y + 28.0f;
    const float bottom = bounds.y + bounds.h - 10.0f;
    const bool hasFader = (bottom > top + 22.0f);
    const RectPx faderTemplate{0.0f, top + 6.0f, 24.0f, bottom - top - 12.0f};

    if (justPressed && state.drag == MixerState::Drag::None) {
        const std::size_t visibleTracks = std::min(mixer.trackCount(), kMaxSnapshotTracks);
        for (std::size_t i = 0; i < visibleTracks; ++i) {
            const float stripX = bounds.x + static_cast<float>(i) * theme::kStripW;
            if (stripX >= bounds.x + tracksW) break;
            const float actualW = std::min(theme::kStripW, bounds.x + tracksW - stripX);

            auto& tr = mixer.trackAt(i);
            const RectPx muteRect{stripX + 41.0f, bottom - 40.0f, 18.0f, 18.0f};
            const RectPx soloRect{stripX + 41.0f, bottom - 19.0f, 18.0f, 18.0f};
            const RectPx panRect{stripX + 50.0f - 13.0f, bounds.y + 42.0f - 13.0f, 26.0f, 26.0f};
            const RectPx faderRect{stripX + actualW - 36.0f, faderTemplate.y, faderTemplate.w, faderTemplate.h};

            if (pointInRect(muteRect, mouse.x, mouse.y)) {
                tr.setMute(!tr.isMuted());
                return;
            }
            if (pointInRect(soloRect, mouse.x, mouse.y)) {
                tr.setSolo(!tr.isSolo());
                return;
            }
            if (pointInRect(panRect, mouse.x, mouse.y)) {
                state.drag = MixerState::Drag::TrackPan;
                state.activeTrack = i;
                state.dragStartY = mouse.y;
                state.dragStartVal = tr.getPan();
                return;
            }
            if (hasFader && pointInRect(faderRect, mouse.x, mouse.y)) {
                state.drag = MixerState::Drag::TrackFader;
                state.activeTrack = i;
                const float norm = 1.0f - sanitize01((mouse.y - faderRect.y) / faderRect.h);
                tr.setGain(norm);
                return;
            }
        }

        if (masterW > 1.0f && hasFader) {
            const float masterX = bounds.x + tracksW + gapW;
            const RectPx masterFaderRect{masterX + masterW - 36.0f, faderTemplate.y, faderTemplate.w, faderTemplate.h};
            if (pointInRect(masterFaderRect, mouse.x, mouse.y)) {
                state.drag = MixerState::Drag::MasterFader;
                const float norm = 1.0f - sanitize01((mouse.y - masterFaderRect.y) / masterFaderRect.h);
                engine.setMasterGain(norm * kMaxMasterGain);
                return;
            }
        }
    }

    if (!mouse.leftDown || state.drag == MixerState::Drag::None) return;

    if (state.drag == MixerState::Drag::TrackFader && hasFader && state.activeTrack < mixer.trackCount()) {
        const float stripX = bounds.x + static_cast<float>(state.activeTrack) * theme::kStripW;
        const float actualW = std::min(theme::kStripW, std::max(0.0f, bounds.x + tracksW - stripX));
        const RectPx faderRect{stripX + actualW - 36.0f, faderTemplate.y, faderTemplate.w, faderTemplate.h};
        const float norm = 1.0f - sanitize01((mouse.y - faderRect.y) / faderRect.h);
        mixer.trackAt(state.activeTrack).setGain(norm);
    } else if (state.drag == MixerState::Drag::TrackPan && state.activeTrack < mixer.trackCount()) {
        const float delta = (state.dragStartY - mouse.y) / 80.0f;
        const float nextPan = std::clamp(state.dragStartVal + delta, -1.0f, 1.0f);
        mixer.trackAt(state.activeTrack).setPan(nextPan);
    } else if (state.drag == MixerState::Drag::MasterFader && masterW > 1.0f && hasFader) {
        const float masterX = bounds.x + tracksW + gapW;
        const RectPx masterFaderRect{masterX + masterW - 36.0f, faderTemplate.y, faderTemplate.w, faderTemplate.h};
        const float norm = 1.0f - sanitize01((mouse.y - masterFaderRect.y) / masterFaderRect.h);
        engine.setMasterGain(norm * kMaxMasterGain);
    }
}

} // namespace aura::ui

#include "ui/MixerWidget.hpp"
#include "ui/TrackColours.hpp"
#include "ui/QuadBatch.hpp"
#include "ui/Layout2D.hpp"
#include "ui/AuraTheme.hpp"
#include "ui/TextDraw.hpp"
#include "ui/SmoothScroll.hpp"

#include "Mixer.hpp"
#include "AudioEngine.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>

namespace aura::ui {

namespace {

constexpr float kStripW = 104.0f;    // one track strip
constexpr float kMasterW = 96.0f;    // the master strip at the right
constexpr float kPad = 6.0f;         // gap between the strips and the master strip
constexpr float kMaxMasterGain = 1.5f;
constexpr float kScrollbarH = 10.0f;
constexpr float kScrollbarPad = 2.0f;
const ColorRgb& kScrollTrack = theme::kScrollTrack;
const ColorRgb& kScrollGrab = theme::kScrollGrab;
const ColorRgb& kScrollGrabActive = theme::kScrollGrabActive;
constexpr float kMinThumbW = 24.0f;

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
    const float maxW = std::max(0.0f, box.w - 8.0f);
    const std::string fitted = fitTextCached(font, text, maxW, EllipsisMode::Middle);
    if (fitted.empty()) return;

    const float textW = font.measureTextWidth(fitted.c_str());
    const float lineH = font.ascent() - font.descent();
    const float x = (textW > box.w - 4.0f)
        ? box.x + 4.0f
        : std::floor(box.x + (box.w - textW) * 0.5f);
    const float top = std::floor(box.y + (box.h - lineH) * 0.5f);
    emitTextPx(
        batch,
        font,
        fitted.c_str(),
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

void drawBoxFill(
    QuadBatch& batch,
    RectPx r,
    int vw,
    int vh,
    ColorRgb fill = theme::kPaper
) noexcept {
    if (r.w <= 0.0f || r.h <= 0.0f) return;
    addRectPxSafe(batch, r, vw, vh, fill.r, fill.g, fill.b, 2);
}

void drawBoxOutline(
    QuadBatch& batch,
    RectPx r,
    int vw,
    int vh,
    ColorRgb border = theme::kInk
) noexcept {
    if (r.w <= 0.0f || r.h <= 0.0f) return;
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

[[nodiscard]] RectPx clipRectToBox(RectPx r, RectPx clip) noexcept {
    if (r.w <= 0.0f || r.h <= 0.0f || clip.w <= 0.0f || clip.h <= 0.0f) {
        return RectPx{};
    }
    const float x0 = std::max(r.x, clip.x);
    const float y0 = std::max(r.y, clip.y);
    const float x1 = std::min(r.x + r.w, clip.x + clip.w);
    const float y1 = std::min(r.y + r.h, clip.y + clip.h);
    if (x1 <= x0 || y1 <= y0) {
        return RectPx{};
    }
    return RectPx{x0, y0, x1 - x0, y1 - y0};
}

void drawClippedMeter(
    QuadBatch& batch,
    RectPx r,
    RectPx clip,
    float level,
    int vw,
    int vh
) noexcept {
    const RectPx box = clipRectToBox(r, clip);
    if (box.w <= 1.0f || box.h <= 1.0f) return;

    const float clamped = sanitize01(sanitizePeak(level));
    const ColorRgb fillCol = clamped > 0.9f ? theme::kLoud : theme::kShade;

    addRectPxSafe(batch, box, vw, vh, theme::kPaper.r, theme::kPaper.g, theme::kPaper.b, 2);
    if (clamped > 0.0f) {
        const float fillH = box.h * clamped;
        addRectPxSafe(
            batch,
            RectPx{box.x, box.y + (box.h - fillH), box.w, fillH},
            vw,
            vh,
            fillCol.r,
            fillCol.g,
            fillCol.b,
            1
        );
    }
    emitRectOutlinePx(batch, box, vw, vh, 1.0f, theme::kInk.r, theme::kInk.g, theme::kInk.b);
}

void drawClippedFader(
    QuadBatch& batch,
    RectPx trackRect,
    RectPx clip,
    float normValue,
    int vw,
    int vh
) noexcept {
    if (trackRect.w <= 2.0f || trackRect.h <= 4.0f) return;
    const float shown = sanitize01(normValue);
    const float cx = trackRect.x + trackRect.w * 0.5f;
    const float thumbY = trackRect.y + (1.0f - shown) * trackRect.h;

    const RectPx slot{cx - 2.0f, trackRect.y, 4.0f, trackRect.h};
    const RectPx thumb{cx - 8.0f, thumbY - 9.0f, 16.0f, 18.0f};
    const RectPx tick{cx - 6.0f, thumbY - 1.0f, 12.0f, 2.0f};

    if (const RectPx cSlot = clipRectToBox(slot, clip); cSlot.w > 0.0f && cSlot.h > 0.0f) {
        addRectPxSafe(batch, cSlot, vw, vh, theme::kPaper.r, theme::kPaper.g, theme::kPaper.b, 2);
        emitRectOutlinePx(batch, cSlot, vw, vh, 1.0f, theme::kInk.r, theme::kInk.g, theme::kInk.b);
    }
    if (const RectPx cThumb = clipRectToBox(thumb, clip); cThumb.w > 0.0f && cThumb.h > 0.0f) {
        addRectPxSafe(batch, cThumb, vw, vh, theme::kPaper.r, theme::kPaper.g, theme::kPaper.b, 1);
        emitRectOutlinePx(batch, cThumb, vw, vh, 1.0f, theme::kInk.r, theme::kInk.g, theme::kInk.b);
    }
    if (const RectPx cTick = clipRectToBox(tick, clip); cTick.w > 0.0f && cTick.h > 0.0f) {
        addRectPxSafe(batch, cTick, vw, vh, theme::kInk.r, theme::kInk.g, theme::kInk.b, 0);
    }
}

// A small red square: an automation lane drives this control.
// Hollow when a hand move has taken the knob from the lane (until the next play).
void drawDrivenMark(QuadBatch& batch, float x, float y, bool hollow, RectPx clip, int vw, int vh) noexcept {
    const auto fillBox = [&](RectPx r) {
        if (const RectPx box = clipRectToBox(r, clip); box.w > 0.0f && box.h > 0.0f) {
            addRectPxSafe(batch, box, vw, vh, theme::kLoud.r, theme::kLoud.g, theme::kLoud.b, 3);
        }
    };
    if (!hollow) { fillBox(RectPx{x, y, 5.0f, 5.0f}); return; }
    fillBox(RectPx{x, y, 5.0f, 1.0f});
    fillBox(RectPx{x, y + 4.0f, 5.0f, 1.0f});
    fillBox(RectPx{x, y + 1.0f, 1.0f, 3.0f});
    fillBox(RectPx{x + 4.0f, y + 1.0f, 1.0f, 3.0f});
}

void drawClippedToggle(
    QuadBatch& batch,
    const FontAtlas& font,
    const char* label,
    RectPx r,
    RectPx clip,
    bool active,
    int vw,
    int vh,
    std::vector<GlyphQuadPx>& scratch
) noexcept {
    const RectPx box = clipRectToBox(r, clip);
    if (box.w <= 0.0f || box.h <= 0.0f) return;

    // Same look as the M / S buttons in the track headers: inverted when on.
    const ColorRgb fill = active ? theme::kInk : theme::kPaper;
    const ColorRgb textCol = active ? theme::kPaper : theme::kInk;
    addRectPxSafe(batch, box, vw, vh, fill.r, fill.g, fill.b, 1);
    emitRectOutlinePx(batch, box, vw, vh, 1.0f, theme::kInk.r, theme::kInk.g, theme::kInk.b);

    const RectPx textClip = clipRectToBox(r, clip);
    if (textClip.w > 0.0f && textClip.h > 0.0f && label && label[0] != '\0') {
        const float textW = font.measureTextWidth(label);
        const float lineH = font.ascent() - font.descent();
        const float x = (textW > r.w - 4.0f)
            ? r.x + 4.0f
            : std::floor(r.x + (r.w - textW) * 0.5f);
        const float top = std::floor(r.y + (r.h - lineH) * 0.5f);
        emitTextPx(
            batch,
            font,
            label,
            x,
            top + font.ascent(),
            vw,
            vh,
            textCol.r,
            textCol.g,
            textCol.b,
            scratch,
            &textClip
        );
    }
}

void drawClippedPanDial(
    QuadBatch& batch,
    float centerX,
    float centerY,
    float pan,
    RectPx tracksClip,
    float bottomLimit,
    int vw,
    int vh
) noexcept {
    if (vw <= 0 || vh <= 0) return;

    constexpr float kDiameter = 24.0f;
    constexpr float kRadius = kDiameter * 0.5f;
    constexpr float kBorderPx = 1.0f;
    constexpr int kKnobSegments = 64;
    constexpr int kPivotSegments = 24;
    const RectPx knobRect{centerX - kRadius, centerY - kRadius, kDiameter, kDiameter};

    const float maxBottom = std::min(tracksClip.y + tracksClip.h, bottomLimit);
    const RectPx effectiveClip{
        tracksClip.x,
        tracksClip.y,
        tracksClip.w,
        std::max(0.0f, maxBottom - tracksClip.y)
    };

    const RectPx clipped = clipRectToBox(knobRect, effectiveClip);
    if (clipped.w <= 0.0f || clipped.h <= 0.0f) return;

    auto drawKnobGeometry = [&]() noexcept {
        const float cx = knobRect.x + kRadius;
        const float cy = knobRect.y + kRadius;
        const float innerR = std::max(1.0f, kRadius - kBorderPx);

        // Outer ink ring + inner paper face with subtle outer rim AA
        emitClippedCirclePx(
            batch, cx, cy, kRadius, effectiveClip, vw, vh,
            theme::kInk.r, theme::kInk.g, theme::kInk.b, kKnobSegments
        );
        emitClippedCirclePx(
            batch, cx, cy, innerR, effectiveClip, vw, vh,
            theme::kPaper.r, theme::kPaper.g, theme::kPaper.b, kKnobSegments
        );

        // Small center pivot
        emitClippedCirclePx(
            batch, cx, cy, 1.5f, effectiveClip, vw, vh,
            theme::kGrid.r, theme::kGrid.g, theme::kGrid.b, kPivotSegments
        );

        // Radial pointer line from near center hub out toward rim
        constexpr float kPi = 3.14159265358979323846f;
        const float clampedPan = sanitizePan(pan);
        const float t = (clampedPan + 1.0f) * 0.5f;
        const float angle = (-0.75f + 1.50f * t) * kPi;

        const float startDist = 2.0f;
        const float endDist = innerR * 0.78f;

        const float x0 = cx + std::sin(angle) * startDist;
        const float y0 = cy - std::cos(angle) * startDist;
        const float x1 = cx + std::sin(angle) * endDist;
        const float y1 = cy - std::cos(angle) * endDist;

        // Knob line
        emitClippedLinePx(
            batch, x0, y0, x1, y1, 2.0f, effectiveClip, vw, vh,
            theme::kInk.r, theme::kInk.g, theme::kInk.b
        );
    };

    drawKnobGeometry();
}

void drawClippedStrip(
    QuadBatch& batch,
    const FontAtlas& font,
    const TrackSnapshot& tr,
    RectPx stripRect,
    RectPx tracksClip,
    float stripBottomLimit,
    int vw,
    int vh,
    std::vector<GlyphQuadPx>& scratch,
    const MixerRenameView* rename
) noexcept {
    if (clipRectToBox(stripRect, tracksClip).w <= 0.0f) return;

    const char* trackTitle = tr.name[0] != '\0' ? tr.name : "TRACK";
    const RectPx headerBox{stripRect.x, stripRect.y, stripRect.w, 20.0f};
    const RectPx clippedHeader = clipRectToBox(headerBox, tracksClip);
    if (rename != nullptr && rename->text != nullptr && clippedHeader.w > 0.0f && clippedHeader.h > 0.0f) {
        // The name as a text box; the text scrolls so the cursor stays visible.
        const RectPx box = MixerWidget::renameBox(headerBox.x, headerBox.y);
        drawBoxFill(batch, clipRectToBox(box, tracksClip), vw, vh, theme::kPaper);
        for (const RectPx& edge : {RectPx{box.x, box.y, box.w, 1.0f}, RectPx{box.x, box.y + box.h - 1.0f, box.w, 1.0f},
                                   RectPx{box.x, box.y, 1.0f, box.h}, RectPx{box.x + box.w - 1.0f, box.y, 1.0f, box.h}}) {
            drawBoxFill(batch, clipRectToBox(edge, tracksClip), vw, vh, theme::kInk);
        }
        const std::string& txt = *rename->text;
        const std::size_t cur = std::min(rename->cursor, txt.size());
        const std::size_t anc = std::min(rename->anchor, txt.size());
        const auto widthTo = [&](std::size_t bytes) { return font.measureTextWidth(txt.substr(0, bytes).c_str()); };
        const float toCursor = widthTo(cur);
        const float shift = MixerWidget::renameShift(font, txt, cur, box.w);
        const float textX = box.x + 4.0f - shift;
        const float lineH = font.ascent() - font.descent();
        const float top = std::floor(box.y + (box.h - lineH) * 0.5f);
        const RectPx inner = clipRectToBox(RectPx{box.x + 1.0f, box.y + 1.0f, box.w - 2.0f, box.h - 2.0f}, tracksClip);
        if (inner.w > 0.0f && inner.h > 0.0f) {
            if (cur != anc) {   // the selection, behind the text
                const float x0 = std::floor(textX + widthTo(std::min(cur, anc)));
                const float x1 = std::ceil(textX + widthTo(std::max(cur, anc)));
                drawBoxFill(batch, clipRectToBox(RectPx{x0, top, x1 - x0, lineH}, inner), vw, vh, theme::kGrid);
            }
            emitTextPx(batch, font, txt.c_str(), textX, top + font.ascent(), vw, vh,
                       theme::kInk.r, theme::kInk.g, theme::kInk.b, scratch, &inner);
            drawBoxFill(batch, clipRectToBox(RectPx{std::floor(textX + toCursor), top, 1.0f, lineH}, inner),
                        vw, vh, theme::kInk);
        }
    } else if (clippedHeader.w > 0.0f && clippedHeader.h > 0.0f) {
        const float maxW = std::max(0.0f, headerBox.w - 8.0f);
        const std::string fitted = fitTextEllipsis(font, trackTitle, maxW, EllipsisMode::Middle);
        if (!fitted.empty()) {
            const float textW = font.measureTextWidth(fitted.c_str());
            const float lineH = font.ascent() - font.descent();
            const float x = (textW > headerBox.w - 4.0f)
                ? headerBox.x + 4.0f
                : std::floor(headerBox.x + (headerBox.w - textW) * 0.5f);
            const float top = std::floor(headerBox.y + (headerBox.h - lineH) * 0.5f);
            emitTextPx(
                batch,
                font,
                fitted.c_str(),
                x,
                top + font.ascent(),
                vw,
                vh,
                theme::kInk.r,
                theme::kInk.g,
                theme::kInk.b,
                scratch,
                &clippedHeader
            );
        }
    }

    if (const RectPx divider = clipRectToBox(RectPx{stripRect.x, stripRect.y + 20.0f, stripRect.w, 1.0f}, tracksClip);
        divider.w > 0.0f && divider.h > 0.0f) {
        addRectPxSafe(batch, divider, vw, vh, theme::kInk.r, theme::kInk.g, theme::kInk.b, 1);
    }

    // The track's colour, as a band under the name (grey when it has none).
    {
        const ColorRgb c = tr.isBus ? theme::kInk
                           : (tr.colour > 0 && tr.colour < kTrackColourCount) ? kTrackColours[tr.colour] : theme::kGrid;
        if (const RectPx band = clipRectToBox(RectPx{stripRect.x + 1.0f, stripRect.y + 21.0f, stripRect.w - 1.0f, 5.0f}, tracksClip);
            band.w > 0.0f && band.h > 0.0f) {
            addRectPxSafe(batch, band, vw, vh, c.r, c.g, c.b, 1);
            }
    }

    const float top = stripRect.y + 28.0f;
    const float bottom = stripRect.y + stripRect.h - 10.0f;
    if (bottom > top + 8.0f) {
        drawClippedMeter(
            batch,
            RectPx{stripRect.x + 8.0f, top, 9.0f, bottom - top},
            tracksClip,
            tr.peakLeft,
            vw,
            vh
        );
        drawClippedMeter(
            batch,
            RectPx{stripRect.x + 21.0f, top, 9.0f, bottom - top},
            tracksClip,
            tr.peakRight,
            vw,
            vh
        );
        if (bottom - top > 14.0f) {
            drawClippedFader(
                batch,
                RectPx{stripRect.x + stripRect.w - 36.0f, top + 6.0f, 24.0f, bottom - top - 12.0f},
                tracksClip,
                sanitize01(tr.gain),
                vw,
                vh
            );
        }
    }

    drawClippedPanDial(
        batch,
        stripRect.x + 50.0f,
        stripRect.y + 42.0f,
        tr.pan,
        tracksClip,
        stripBottomLimit,
        vw,
        vh
    );

    const float ctrlBottom = stripBottomLimit - 10.0f;
    drawClippedToggle(
        batch,
        font,
        "M",
        RectPx{stripRect.x + 41.0f, ctrlBottom - 40.0f, 18.0f, 18.0f},
        tracksClip,
        tr.muted,
        vw,
        vh,
        scratch
    );
    if (!tr.isBus) {   // a return bus has no solo
        drawClippedToggle(
            batch,
            font,
            "S",
            RectPx{stripRect.x + 41.0f, ctrlBottom - 19.0f, 18.0f, 18.0f},
            tracksClip,
            tr.solo,
            vw,
            vh,
            scratch
        );
    }

    // Marks on the controls that a lane drives.
    if (tr.gainDriven && bottom - top > 14.0f) {
        const float faderH = bottom - top - 12.0f;
        drawDrivenMark(batch, stripRect.x + stripRect.w - 18.0f, top + 6.0f + (1.0f - sanitize01(tr.gain)) * faderH - 2.5f, tr.gainHand, tracksClip, vw, vh);
    }
    if (tr.panDriven) drawDrivenMark(batch, stripRect.x + 50.0f + 8.0f, stripRect.y + 42.0f - 14.0f, tr.panHand, tracksClip, vw, vh);
    if (tr.muteDriven) drawDrivenMark(batch, stripRect.x + 41.0f + 12.0f, ctrlBottom - 40.0f + 1.0f, tr.muteHand, tracksClip, vw, vh);

    const float sepX = stripRect.x + stripRect.w;
    if (const RectPx sepRect = clipRectToBox(RectPx{sepX, stripRect.y, 1.0f, stripRect.h}, tracksClip);
        sepRect.w > 0.0f && sepRect.h > 0.0f) {
        addRectPxSafe(batch, sepRect, vw, vh, theme::kInk.r, theme::kInk.g, theme::kInk.b, 1);
    }
}

struct MixerScrollLayout {
    bool visible{false};
    float maxScrollPx{0.0f};
    RectPx barRect{};
    RectPx thumbRect{};
};

MixerScrollLayout computeMixerScrollLayout(
    RectPx bounds,
    float tracksW,
    std::size_t visibleTracks,
    float scrollPx
) noexcept {
    MixerScrollLayout out{};
    const float totalW = static_cast<float>(visibleTracks) * kStripW;
    if (tracksW <= 2.0f || bounds.h <= (kScrollbarH + 36.0f) || totalW <= tracksW) {
        return out;
    }

    out.visible = true;
    out.maxScrollPx = std::max(0.0f, totalW - tracksW);
    out.barRect = RectPx{
        bounds.x + kScrollbarPad,
        bounds.y + bounds.h - kScrollbarH - kScrollbarPad,
        std::max(0.0f, tracksW - 2.0f * kScrollbarPad),
        kScrollbarH
    };

    if (out.barRect.w <= 1.0f || out.maxScrollPx <= 0.0f) {
        out.visible = false;
        return out;
    }

    const float ratio = std::clamp(tracksW / totalW, 0.0f, 1.0f);
    const float thumbW = std::clamp(out.barRect.w * ratio, std::min(kMinThumbW, out.barRect.w), out.barRect.w);
    const float travelW = std::max(0.0f, out.barRect.w - thumbW);
    const float clampedScroll = std::clamp(scrollPx, 0.0f, out.maxScrollPx);
    const float thumbX = out.barRect.x + (travelW > 0.0f ? (clampedScroll / out.maxScrollPx) * travelW : 0.0f);

    out.thumbRect = RectPx{thumbX, out.barRect.y, thumbW, out.barRect.h};
    return out;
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
    ScissorGuard::GlScissorFn glScissorFn,
    float scrollPx,
    bool scrollGrabbed,
    const MixerRenameView* rename
) const noexcept {
    if (viewportW <= 0 || viewportH <= 0 || bounds.w <= 0.0f || bounds.h <= 0.0f) return;

    const std::size_t visibleTracks = std::min(snapshot.trackCount, kMaxSnapshotTracks);
    // The track strips, then the return bus strips (strip i >= visibleTracks is bus i - visibleTracks).
    const std::size_t stripCount = visibleTracks + std::min(snapshot.busCount, kMaxSnapshotBuses);
    const auto stripSnapshot = [&](std::size_t i) -> const TrackSnapshot& {
        return i < visibleTracks ? snapshot.tracks[i] : snapshot.buses[i - visibleTracks];
    };

    drawClippedRegion(
        batch,
        bounds,
        viewportW,
        viewportH,
        glEnableFn,
        glDisableFn,
        glScissorFn,
        [&](QuadBatch& clippedBatch) noexcept {
            const float masterW = std::min(kMasterW, std::max(0.0f, bounds.w));
            const float gapW = (bounds.w > masterW + kPad) ? kPad : 0.0f;
            const float tracksW = std::max(0.0f, bounds.w - masterW - gapW);

            const MixerScrollLayout scroll = computeMixerScrollLayout(
                bounds,
                tracksW,
                stripCount,
                scrollPx
            );
            const float clampedScroll = std::clamp(scrollPx, 0.0f, scroll.maxScrollPx);
            const float stripBottomLimit = scroll.visible
                ? std::max(bounds.y, scroll.barRect.y - 3.0f)
                : (bounds.y + bounds.h);
            const float stripH = std::max(0.0f, stripBottomLimit - bounds.y);

            // Pass 1: Fills, meters, faders, knobs, toggles, and master strip
            if (tracksW > 1.0f && stripH > 0.0f) {
                const RectPx tracksBox{bounds.x, bounds.y, tracksW, stripH};
                drawBoxFill(clippedBatch, tracksBox, viewportW, viewportH, theme::kPaper);

                const float rightEdge = bounds.x + tracksW;
                for (std::size_t i = 0; i < stripCount; ++i) {
                    const float rawX = bounds.x + static_cast<float>(i) * kStripW - clampedScroll;
                    if (rawX + kStripW <= bounds.x) continue;
                    if (rawX >= rightEdge) break;

                    const RectPx stripRect{rawX, bounds.y, kStripW, stripH};
                    drawClippedStrip(
                        clippedBatch,
                        font,
                        stripSnapshot(i),
                        stripRect,
                        tracksBox,
                        stripBottomLimit,
                        viewportW,
                        viewportH,
                        glyphScratch,
                        (rename != nullptr && rename->track == static_cast<int>(i)) ? rename : nullptr
                    );
                }

                if (scroll.visible) {
                    drawBoxFill(clippedBatch, scroll.barRect, viewportW, viewportH, kScrollTrack);
                    const RectPx t = scroll.thumbRect;
                    drawBoxFill(clippedBatch,
                                RectPx{t.x + 1.0f, t.y + 1.0f, std::max(0.0f, t.w - 2.0f), std::max(0.0f, t.h - 2.0f)},
                                viewportW, viewportH, scrollGrabbed ? kScrollGrabActive : kScrollGrab);
                }
            }

            if (masterW > 1.0f) {
                const float masterX = bounds.x + tracksW + gapW;
                const RectPx masterBox{masterX, bounds.y, masterW, bounds.h};
                drawBoxFill(clippedBatch, masterBox, viewportW, viewportH, theme::kPaper);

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
                const float mTop = masterBox.y + 28.0f;
                const float mBottom = masterBox.y + masterBox.h - 10.0f;
                if (snapshot.masterGainDriven && mBottom - mTop > 14.0f) {
                    const float faderH = mBottom - mTop - 12.0f;
                    drawDrivenMark(clippedBatch, masterBox.x + masterBox.w - 18.0f, mTop + 6.0f + (1.0f - normMasterGain) * faderH - 2.5f, snapshot.masterGainHand, masterBox, viewportW, viewportH);
                }
            }

            // Pass 2: Container, strip divider, scrollbar, and master borders above scrolled knobs
            if (tracksW > 1.0f && stripH > 0.0f) {
                const RectPx tracksBox{bounds.x, bounds.y, tracksW, stripH};
                const float rightEdge = bounds.x + tracksW;
                for (std::size_t i = 0; i < stripCount; ++i) {
                    const float rawX = bounds.x + static_cast<float>(i) * kStripW - clampedScroll;
                    if (rawX + kStripW <= bounds.x) continue;
                    if (rawX >= rightEdge) break;

                    // A double line between the last track and the first return bus.
                    const bool lastTrack = (i + 1 == visibleTracks) && stripCount > visibleTracks;
                    const float sepX = rawX + kStripW - (lastTrack ? 1.0f : 0.0f);
                    if (const RectPx sepRect = clipRectToBox(RectPx{sepX, bounds.y, lastTrack ? 3.0f : 1.0f, stripH}, tracksBox);
                        sepRect.w > 0.0f && sepRect.h > 0.0f) {
                        addRectPxSafe(
                            clippedBatch,
                            sepRect,
                            viewportW,
                            viewportH,
                            theme::kInk.r,
                            theme::kInk.g,
                            theme::kInk.b,
                            1
                        );
                    }
                }

                drawBoxOutline(clippedBatch, tracksBox, viewportW, viewportH, theme::kInk);
            }

            if (masterW > 1.0f) {
                const float masterX = bounds.x + tracksW + gapW;
                const RectPx masterBox{masterX, bounds.y, masterW, bounds.h};
                drawBoxOutline(clippedBatch, masterBox, viewportW, viewportH, theme::kInk);
            }
        }
    );
}

RectPx MixerWidget::renameBox(float stripX, float top) noexcept {
    return RectPx{stripX + 3.0f, top + 2.0f, kStripW - 6.0f, 17.0f};
}

float MixerWidget::renameShift(const FontAtlas& font, const std::string& text, std::size_t cursor,
                               float boxW) noexcept {
    const float availW = boxW - 8.0f;
    const float toCursor = font.measureTextWidth(text.substr(0, std::min(cursor, text.size())).c_str());
    return std::max(0.0f, toCursor - (availW - 2.0f));
}

std::size_t MixerWidget::renameByteAt(const FontAtlas& font, const std::string& text, std::size_t cursor,
                                      float boxW, float mouseX) noexcept {
    const float target = mouseX - 4.0f + renameShift(font, text, cursor, boxW);
    std::size_t best = 0;
    float bestD = 1.0e9f;
    for (std::size_t k = 0;;) {
        const float d = std::fabs(font.measureTextWidth(text.substr(0, k).c_str()) - target);
        if (d < bestD) { bestD = d; best = k; }
        if (k >= text.size()) break;
        ++k;
        while (k < text.size() && (static_cast<unsigned char>(text[k]) & 0xC0) == 0x80) ++k;   // whole UTF-8 characters
    }
    return best;
}

void MixerWidget::update(
    MixerState& state,
    const MouseInputState& mouse,
    float dtSec,
    RectPx bounds,
    Mixer& mixer,
    AudioEngine& engine
) noexcept {
    const bool justPressed = mouse.leftPressed || (!state.prevLeftDown && mouse.leftDown);
    state.prevLeftDown = mouse.leftDown;

    if (!mouse.leftDown || mouse.leftReleased) {
        if (state.drag == MixerState::Drag::TrackFader || state.drag == MixerState::Drag::TrackPan) {
            // The drag is over: if it moved the value, that is one undo step.
            const bool isPan = state.drag == MixerState::Drag::TrackPan;
            const std::size_t nTracks = std::min(mixer.trackCount(), kMaxSnapshotTracks);
            const std::size_t strip = state.activeTrack;
            bool valid = false;
            float now = 0.0f;
            if (strip < nTracks) {
                const auto& tr = mixer.trackAt(strip);
                valid = !tr.isRemoved();
                now = isPan ? tr.getPan() : tr.getGain();
            } else if (strip - nTracks < std::min(mixer.returnBusCount(), kMaxSnapshotBuses)) {
                const ReturnBus& bus = mixer.returnBusAt(strip - nTracks);
                valid = true;
                now = isPan ? bus.getPan() : bus.getGain();
            }
            if (valid && std::fabs(now - state.dragFrom) > 1e-4f) {
                state.edit = MixerState::Edit{true, isPan ? MixerState::Edit::Pan : MixerState::Edit::Gain, strip,
                                              state.dragFrom, now};
            }
        }
        state.drag = MixerState::Drag::None;
    }

    if (bounds.w <= 0.0f || bounds.h <= 0.0f) {
        state.scrollPx = 0.0f;
        return;
    }

    const std::size_t visibleTracks = std::min(mixer.trackCount(), kMaxSnapshotTracks);
    // Strips: the tracks, then the return buses (strip i >= visibleTracks is bus i - visibleTracks).
    const std::size_t stripCount = visibleTracks + std::min(mixer.returnBusCount(), kMaxSnapshotBuses);
    const float masterW = std::min(kMasterW, std::max(0.0f, bounds.w));
    const float gapW = (bounds.w > masterW + kPad) ? kPad : 0.0f;
    const float tracksW = std::max(0.0f, bounds.w - masterW - gapW);

    MixerScrollLayout scroll = computeMixerScrollLayout(bounds, tracksW, stripCount, state.scrollPx);
    state.scrollPx = std::clamp(state.scrollPx, 0.0f, scroll.maxScrollPx);

    state.targetScrollPx = std::clamp(state.targetScrollPx, 0.0f, scroll.maxScrollPx);

    // Wheel scrolling when hovering over the mixer region
    if (scroll.visible && state.drag == MixerState::Drag::None && pointInRect(bounds, mouse.x, mouse.y)) {
        const float wheelSteps = (std::fabs(mouse.wheelX) > 0.0f) ? -mouse.wheelX : -mouse.wheelY;
        if (std::fabs(wheelSteps) > 0.0f) {
            state.targetScrollPx = std::clamp(
                state.targetScrollPx + wheelSteps * scrollStep(kStripW * 0.5f, tracksW),
                                              0.0f, scroll.maxScrollPx);
        }
    }

    // Glide here, before the hit tests below, several of which return early.
    glideTo(state.scrollPx, state.targetScrollPx, dtSec);
    scroll = computeMixerScrollLayout(bounds, tracksW, stripCount, state.scrollPx);

    const float stripBottomLimit = scroll.visible
        ? std::max(bounds.y, scroll.barRect.y - 3.0f)
        : (bounds.y + bounds.h);
    const float stripH = std::max(0.0f, stripBottomLimit - bounds.y);
    const RectPx tracksClip{bounds.x, bounds.y, tracksW, stripH};

    auto controlHit = [&](RectPx ctrlRect) noexcept -> bool {
        return pointInRect(ctrlRect, mouse.x, mouse.y) && pointInRect(tracksClip, mouse.x, mouse.y);
    };

    // The name header of the strip under the pointer (-1: not on one).
    const auto headerAt = [&]() noexcept -> int {
        if (!pointInRect(tracksClip, mouse.x, mouse.y) || mouse.y >= bounds.y + 20.0f) return -1;
        const auto i = static_cast<std::size_t>((mouse.x - bounds.x + state.scrollPx) / kStripW);
        if (i >= stripCount) return -1;
        return (i >= visibleTracks || !mixer.trackAt(i).isRemoved()) ? static_cast<int>(i) : -1;
    };
    if (mouse.leftPressed && state.renameTrack >= 0 && headerAt() != state.renameTrack) state.renameCommit = true;
    // Double-click on a name starts the edit (inside the box being edited it selects all instead, below).
    if (mouse.leftDoubleClicked && headerAt() >= 0 && headerAt() != state.renameTrack) state.renameRequest = headerAt();

    // The mouse on the name box being edited: the owner turns it into cursor and selection.
    state.renameBoxW = 0.0f;
    state.renamePress = state.renameDouble = state.renameHeld = false;
    if (state.renameTrack >= 0 && static_cast<std::size_t>(state.renameTrack) < stripCount) {
        const float stripX = bounds.x + static_cast<float>(state.renameTrack) * kStripW - state.scrollPx;
        const RectPx box = renameBox(stripX, bounds.y);
        if (box.x + box.w > bounds.x && box.x < bounds.x + tracksW) {
            state.renameBoxW = box.w;
            state.renameMouseX = mouse.x - box.x;
            state.renameHeld = mouse.leftDown;
            if (mouse.leftPressed && pointInRect(box, mouse.x, mouse.y) && pointInRect(tracksClip, mouse.x, mouse.y)) {
                state.renamePress = true;
                state.renameDouble = mouse.leftDoubleClicked;
            }
        }
    }

    // Right-click on a strip asks for its track menu.
    if (mouse.rightPressed && state.drag == MixerState::Drag::None && pointInRect(tracksClip, mouse.x, mouse.y)) {
        const auto i = static_cast<std::size_t>((mouse.x - bounds.x + state.scrollPx) / kStripW);
        if (i < visibleTracks && !mixer.trackAt(i).isRemoved()) {
            state.menuTrack = static_cast<int>(i);
            state.menuX = mouse.x;
            state.menuY = mouse.y;
        }
    }

    const float top = bounds.y + 28.0f;
    const float bottom = stripBottomLimit - 10.0f;
    const bool hasFader = (bottom > top + 22.0f);
    const RectPx faderTemplate{0.0f, top + 6.0f, 24.0f, bottom - top - 12.0f};

    if (justPressed && state.drag == MixerState::Drag::None) {
        if (scroll.visible && pointInRect(scroll.barRect, mouse.x, mouse.y)) {
            const bool onThumb = pointInRect(scroll.thumbRect, mouse.x, mouse.y);
            state.scrollGrabOffset = onThumb
                ? (mouse.x - scroll.thumbRect.x)
                : (scroll.thumbRect.w * 0.5f);
            state.drag = MixerState::Drag::HorizontalScrollbar;
            return;
        }

        const float rightEdge = bounds.x + tracksW;
        for (std::size_t i = 0; i < stripCount; ++i) {
            const float rawX = bounds.x + static_cast<float>(i) * kStripW - state.scrollPx;
            if (rawX + kStripW <= bounds.x) continue;
            if (rawX >= rightEdge) break;

            if (i >= visibleTracks) {   // a return bus strip: mute, pan, fader (no solo)
                ReturnBus& bus = mixer.returnBusAt(i - visibleTracks);
                const RectPx busMute{rawX + 41.0f, bottom - 40.0f, 18.0f, 18.0f};
                const RectPx busPan{rawX + 50.0f - 13.0f, bounds.y + 42.0f - 13.0f, 26.0f, 26.0f};
                const bool busPanVisible = clipRectToBox(
                    busPan,
                    RectPx{tracksClip.x, tracksClip.y, tracksClip.w, std::max(0.0f, stripBottomLimit - tracksClip.y)}
                ).w > 0.0f;
                const RectPx busFader{rawX + kStripW - 36.0f, faderTemplate.y, faderTemplate.w, faderTemplate.h};
                if (controlHit(busMute)) {
                    const float was = bus.isMuted() ? 1.0f : 0.0f;
                    bus.setMute(!bus.isMuted());
                    state.edit = MixerState::Edit{true, MixerState::Edit::Mute, i, was, 1.0f - was};
                    return;
                }
                if (busPanVisible && controlHit(busPan)) {
                    state.drag = MixerState::Drag::TrackPan;
                    state.activeTrack = i;
                    state.dragStartY = mouse.y;
                    state.dragStartVal = bus.getPan();
                    state.dragFrom = bus.getPan();
                    return;
                }
                if (hasFader && controlHit(busFader)) {
                    state.drag = MixerState::Drag::TrackFader;
                    state.activeTrack = i;
                    state.dragFrom = bus.getGain();
                    bus.setGain(1.0f - sanitize01((mouse.y - busFader.y) / busFader.h));
                    return;
                }
                continue;
            }

            auto& tr = mixer.trackAt(i);
            if (tr.isRemoved()) continue;

            const RectPx muteRect{rawX + 41.0f, bottom - 40.0f, 18.0f, 18.0f};
            const RectPx soloRect{rawX + 41.0f, bottom - 19.0f, 18.0f, 18.0f};
            const RectPx panRect{rawX + 50.0f - 13.0f, bounds.y + 42.0f - 13.0f, 26.0f, 26.0f};
            const bool panVisible = clipRectToBox(
                panRect,
                RectPx{tracksClip.x, tracksClip.y, tracksClip.w, std::max(0.0f, stripBottomLimit - tracksClip.y)}
            ).w > 0.0f;
            const RectPx faderRect{rawX + kStripW - 36.0f, faderTemplate.y, faderTemplate.w, faderTemplate.h};

            if (controlHit(muteRect)) {
                const float was = tr.isMuted() ? 1.0f : 0.0f;
                tr.setMute(!tr.isMuted());
                state.edit = MixerState::Edit{true, MixerState::Edit::Mute, i, was, 1.0f - was};
                return;
            }
            if (controlHit(soloRect)) {
                const float was = tr.isSolo() ? 1.0f : 0.0f;
                tr.setSolo(!tr.isSolo());
                state.edit = MixerState::Edit{true, MixerState::Edit::Solo, i, was, 1.0f - was};
                return;
            }
            if (panVisible && controlHit(panRect)) {
                state.drag = MixerState::Drag::TrackPan;
                state.activeTrack = i;
                state.dragStartY = mouse.y;
                state.dragStartVal = tr.getPan();
                state.dragFrom = tr.getPan();
                return;
            }
            if (hasFader && controlHit(faderRect)) {
                state.drag = MixerState::Drag::TrackFader;
                state.activeTrack = i;
                state.dragFrom = tr.getGain();
                const float norm = 1.0f - sanitize01((mouse.y - faderRect.y) / faderRect.h);
                tr.setGain(norm);
                return;
            }
        }

        if (masterW > 1.0f && hasFader) {
            const float masterX = bounds.x + tracksW + gapW;
            const RectPx masterFaderRect{
                masterX + masterW - 36.0f,
                faderTemplate.y,
                faderTemplate.w,
                faderTemplate.h
            };
            if (pointInRect(masterFaderRect, mouse.x, mouse.y)) {
                state.drag = MixerState::Drag::MasterFader;
                const float norm = 1.0f - sanitize01((mouse.y - masterFaderRect.y) / masterFaderRect.h);
                engine.setMasterGain(norm * kMaxMasterGain);
                return;
            }
        }
    }

    if (!mouse.leftDown || state.drag == MixerState::Drag::None) return;

    if (state.drag == MixerState::Drag::HorizontalScrollbar && scroll.visible) {
        const float travelW = scroll.barRect.w - scroll.thumbRect.w;
        if (travelW > 0.0f) {
            const float desiredThumbX = mouse.x - scroll.barRect.x - state.scrollGrabOffset;
            const float ratio = std::clamp(desiredThumbX / travelW, 0.0f, 1.0f);
            state.scrollPx = ratio * scroll.maxScrollPx;
            state.targetScrollPx = state.scrollPx;
        }
    }
    else if (state.drag == MixerState::Drag::TrackFader && hasFader && state.activeTrack >= visibleTracks &&
             state.activeTrack < stripCount) {
        const float rawX = bounds.x + static_cast<float>(state.activeTrack) * kStripW - state.scrollPx;
        const RectPx faderRect{rawX + kStripW - 36.0f, faderTemplate.y, faderTemplate.w, faderTemplate.h};
        mixer.returnBusAt(state.activeTrack - visibleTracks)
            .setGain(1.0f - sanitize01((mouse.y - faderRect.y) / faderRect.h));
    }
    else if (state.drag == MixerState::Drag::TrackPan && state.activeTrack >= visibleTracks &&
             state.activeTrack < stripCount) {
        const float delta = (state.dragStartY - mouse.y) / 80.0f;
        mixer.returnBusAt(state.activeTrack - visibleTracks).setPan(std::clamp(state.dragStartVal + delta, -1.0f, 1.0f));
    }
    else if (state.drag == MixerState::Drag::TrackFader && hasFader && state.activeTrack < mixer.trackCount()) {
        auto& tr = mixer.trackAt(state.activeTrack);
        if (tr.isRemoved()) {
            state.drag = MixerState::Drag::None;
            return;
        }
        const float rawX = bounds.x + static_cast<float>(state.activeTrack) * kStripW - state.scrollPx;
        const RectPx faderRect{rawX + kStripW - 36.0f, faderTemplate.y, faderTemplate.w, faderTemplate.h};
        const float norm = 1.0f - sanitize01((mouse.y - faderRect.y) / faderRect.h);
        tr.setGain(norm);
    }
    else if (state.drag == MixerState::Drag::TrackPan && state.activeTrack < mixer.trackCount()) {
        auto& tr = mixer.trackAt(state.activeTrack);
        if (tr.isRemoved()) {
            state.drag = MixerState::Drag::None;
            return;
        }

        const float delta = (state.dragStartY - mouse.y) / 80.0f;
        const float nextPan = std::clamp(state.dragStartVal + delta, -1.0f, 1.0f);
        tr.setPan(nextPan);
    }
    else if (state.drag == MixerState::Drag::MasterFader && masterW > 1.0f && hasFader) {
        const float masterX = bounds.x + tracksW + gapW;
        const RectPx masterFaderRect{
            masterX + masterW - 36.0f,
            faderTemplate.y,
            faderTemplate.w,
            faderTemplate.h
        };
        const float norm = 1.0f - sanitize01((mouse.y - masterFaderRect.y) / masterFaderRect.h);
        engine.setMasterGain(norm * kMaxMasterGain);
    }
}

} // namespace aura::ui

// The timeline / arrangement view.
//
//   +---------------------------------------------+
//   |            TIMELINE / ARRANGEMENT VIEW      |  title   (kTitleH)
//   +--------------+------------------------------+
//   |              | (markers, placeholder)       |  markers (kMarkerH)
//   |              | 1    2    3    4              |  ruler   (kRulerH)
//   |              | ====== loop band ======      |  loop    (kLoopH)
//   +--------------+------------------------------+
//   | Track names  | clips, grid, playhead      | |  lanes   (kLaneH per track, kCollapsedH when folded)
//   |              |                            | |
//   +--------------+----------------------------+-+
//                  |  horizontal scrollbar      |
//
// Everything is drawn in pixels. x goes right, y goes DOWN.
#include "ui/TimelineWidget.hpp"
#include "ui/TrackColours.hpp"

#include "AudioClip.hpp"
#include "ClipCommands.hpp"
#include "UndoStack.hpp"
#include "AutomationTarget.hpp"
#include "Mixer.hpp"
#include "MidiTrack.hpp"
#include "Transport.hpp"
#include "ui/QuadBatch.hpp"
#include "ui/TextDraw.hpp"
#include "ui/AuraTheme.hpp"
#include "ui/SmoothScroll.hpp"
#include "effects/ClapEffect.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

namespace aura::ui {
namespace {

const ColorRgb& kScrollTrack = theme::kScrollTrack;
const ColorRgb& kScrollGrab = theme::kScrollGrab;
const ColorRgb& kScrollGrabActive = theme::kScrollGrabActive;

constexpr float kClipInsetY = 2.0f;     // gap between a clip and its lane edges
constexpr float kClipHeaderH = 12.0f;   // title bar at the top of a clip
constexpr float kClipBodyAlpha = 0.5f;   // how solid a clip's body is (1 = hides the grid behind it, 0 = nothing)
constexpr float kClipTextPad = 5.0f;

using Drag = TimelineState::Drag;

// ---- Clip editing helpers ----
constexpr float kTrimEdgePx = 5.0f;     // grab zone at each end of a clip
constexpr float kMinTrimClipPx = 9.0f;  // narrower clips can only be moved
// The grab zone at each end of a clip `w` px wide: kTrimEdgePx, but never more than a third of
// the clip, so a short clip keeps a middle to move it by.
inline float trimEdgePx(float w) noexcept { return std::min(kTrimEdgePx, std::floor(w / 3.0f)); }
constexpr double kMinRegionBeats = 0.25; // the shortest selection / loop (the engine needs 512 frames)
constexpr float kRegionDragPx = 4.0f;    // the mouse must move this far before a press becomes a region drag
constexpr float kLoopEdgePx = 5.0f;      // grab zone at each end of the loop band in the ruler
constexpr double kMinClipBeats = 0.25;   // the shortest a clip can be (a 16th note), whatever the snap

bool isClipDrag(Drag d) noexcept {
    return d == Drag::ClipMove || d == Drag::ClipTrimStart || d == Drag::ClipTrimEnd ||
           d == Drag::FadeIn || d == Drag::FadeOut;
}

// Fade handles: small squares just under the clip's title bar. The left one sits where the
// fade-in ends, the right one where the fade-out starts. Clips narrower than this have none.
constexpr float kFadeHandle = 8.0f;
constexpr float kMinFadeClipPx = 24.0f;

RectPx fadeInHandle(float x1, float areaTop, float fadePx) noexcept {
    return RectPx{x1 + fadePx, areaTop + 1.0f, kFadeHandle, kFadeHandle};
}
RectPx fadeOutHandle(float x2, float areaTop, float fadePx) noexcept {
    return RectPx{x2 - fadePx - kFadeHandle, areaTop + 1.0f, kFadeHandle, kFadeHandle};
}
bool pointInRectPad(const RectPx& r, float x, float y, float pad) noexcept {
    return x >= r.x - pad && x <= r.x + r.w + pad && y >= r.y - pad && y <= r.y + r.h + pad;
}

// ---- Geometry: where every part of the timeline is. update() and render() both use this. ----

struct Geo {
    RectPx outer{};   // lanes plus scrollbars
    RectPx lanes{};   // the visible part of the lanes (clips are drawn here)
    RectPx marker{};  // strip above the ruler: markers / flags (placeholder)
    RectPx ruler{};
    RectPx loop{};    // strip below the ruler: the loop band
    RectPx heads{};   // track names column
    RectPx corner{};  // under the names, beside the horizontal scrollbar (empty for now)
    RectPx vbar{};    // vertical scrollbar track
    // The bus pane under the track pane: the return buses and the master (their rows and automation lanes). It has its
    // own names column, scrollbar and scroll; the clips never go there. Empty (h = 0) when there is nothing to show.
    RectPx busLanes{};
    RectPx busHeads{};
    RectPx busVbar{};
    float busBase{0.0f};          // where the bus owners start in the owners' stack (= the height of all the tracks)
    float busTotalH{0.0f};        // the height of the bus owners' rows and lanes
    float busMaxScrollY{0.0f};
    RectPx hbar{};    // horizontal scrollbar track (empty if not needed)
    bool hasH{false};
    float totalW{0.0f};
    float totalH{0.0f};
    float maxScrollX{0.0f};
    float maxScrollY{0.0f};
};

// Lane heights. A collapsed track is a thin strip; all lane maths goes through these four.
// Automation owners: the tracks (index 0 .. trackCount-1), then the return buses (trackCount + bus number). A bus
// has a thin row at the bottom of the timeline and, when its "A" button is on, lanes under it like a track's.
// The last owner is the master fader (it only ever has a gain lane).
std::size_t ownerCountOf(const Mixer* mixer) noexcept { return mixer != nullptr ? mixer->trackCount() + mixer->returnBusCount() + 1 : 0; }
// Which ReturnBus an owner past the tracks is: its bus number, or kMaxReturnBuses (Mixer::returnBusAt) for the master.
std::size_t busSlotOf(const Mixer& mixer, std::size_t o) noexcept {
    const std::size_t b = o - mixer.trackCount();
    return b < mixer.returnBusCount() ? b : kMaxReturnBuses;
}
bool isBusOwner(const Mixer& mixer, std::size_t o) noexcept { return o >= mixer.trackCount(); }
// No such owner (or a removed track): nothing to edit.
bool ownerGone(const Mixer& mixer, std::size_t o) noexcept {
    if (o >= ownerCountOf(&mixer)) return true;
    return !isBusOwner(mixer, o) && mixer.trackAt(o).isRemoved();
}
AutomationRig& rigAt(Mixer& mixer, std::size_t o) {
    return isBusOwner(mixer, o) ? mixer.returnBusAt(busSlotOf(mixer, o)).automation : mixer.trackAt(o).automation;
}
const AutomationRig& rigAt(const Mixer& mixer, std::size_t o) {
    return isBusOwner(mixer, o) ? mixer.returnBusAt(busSlotOf(mixer, o)).automation : mixer.trackAt(o).automation;
}
bool& openAt(Mixer& mixer, std::size_t o) {
    return isBusOwner(mixer, o) ? mixer.returnBusAt(busSlotOf(mixer, o)).automationOpen : mixer.trackAt(o).automationOpen;
}
AutomationTargetInfo infoAt(const Mixer& mixer, std::size_t o, const AutomationTarget& target) {
    return isBusOwner(mixer, o) ? describeTarget(target, mixer.returnBusAt(busSlotOf(mixer, o)))
                                : describeTarget(target, mixer.trackAt(o));
}
// Who the recorder files the takes under: a track's index, or kBusFlag | the bus number.
std::uint16_t recorderOwnerAt(const Mixer& mixer, std::size_t o) noexcept {
    return isBusOwner(mixer, o) ? static_cast<std::uint16_t>(AutomationTakeSample::kBusFlag | busSlotOf(mixer, o))
                                : static_cast<std::uint16_t>(o);
}

// A lane value as the knob shows it, for the readout beside a dragged point.
void autoValueText(const AutomationTarget& t, float v, char* out, std::size_t cap) noexcept {
    using Kind = AutomationTarget::Kind;
    switch (t.kind) {
        case Kind::Gain:
        case Kind::SendLevel:
            if (v < 0.0001f) std::snprintf(out, cap, "-inf dB");
            else std::snprintf(out, cap, "%.1f dB", static_cast<double>(20.0f * std::log10(v)));
            break;
        case Kind::Pan: {
            const int pct = static_cast<int>(std::lround(std::fabs(v) * 100.0f));
            if (pct == 0) std::snprintf(out, cap, "Centre");
            else std::snprintf(out, cap, "%d%% %s", pct, v < 0.0f ? "L" : "R");
            break;
        }
        case Kind::Mute: std::snprintf(out, cap, v >= 0.5f ? "Muted" : "On"); break;
        case Kind::Sustain: std::snprintf(out, cap, v >= 0.5f ? "Pedal down" : "Pedal up"); break;
        case Kind::PitchBend: std::snprintf(out, cap, "%+.1f semitones", static_cast<double>(v * 2.0f)); break;
        case Kind::ModWheel: std::snprintf(out, cap, "%d%%", static_cast<int>(std::lround(v * 100.0f))); break;
        default: std::snprintf(out, cap, "%.2f", static_cast<double>(v)); break;
    }
}

float laneHeight(const Mixer* mixer, std::size_t i) noexcept {
    if (mixer != nullptr && i >= mixer->trackCount() && i < ownerCountOf(mixer)) return TimelineWidget::kBusRowH;
    if (mixer == nullptr || i >= mixer->trackCount()) return TimelineWidget::kLaneH;
    const MixerTrack& t = mixer->trackAt(i);
    if (t.collapsed) return TimelineWidget::kCollapsedH;
    if (!(t.laneHeight > 0.0f)) return TimelineWidget::kLaneH;   // 0 = default (also catches NaN)
    return std::clamp(t.laneHeight, TimelineWidget::kMinLaneH, TimelineWidget::kMaxLaneH);
}
// The automation lanes under track i (when it is open and not folded): one row per lane, then the "+ lane" row.
float autoHeight(const Mixer* mixer, std::size_t i) noexcept {
    if (mixer != nullptr && i >= mixer->trackCount() && i < ownerCountOf(mixer)) {
        const ReturnBus& b = mixer->returnBusAt(busSlotOf(*mixer, i));
        if (!b.automationOpen) return 0.0f;
        return static_cast<float>(b.automation.entries().size()) * TimelineWidget::kAutoRowH + TimelineWidget::kAutoAddH;
    }
    if (mixer == nullptr || i >= mixer->trackCount()) return 0.0f;
    const MixerTrack& t = mixer->trackAt(i);
    if (t.collapsed || t.isRemoved() || !t.automationOpen) return 0.0f;
    const std::size_t n = t.automation.entries().size();
    return static_cast<float>(n) * TimelineWidget::kAutoRowH + TimelineWidget::kAutoAddH;
}
// The track and its automation lanes: the space it takes from the lane column.
float stackHeight(const Mixer* mixer, std::size_t i) noexcept { return laneHeight(mixer, i) + autoHeight(mixer, i); }
// Top of lane i, from the top of the first lane.
float laneOffset(const Mixer* mixer, std::size_t i) noexcept {
    float y = 0.0f;
    for (std::size_t k = 0; k < i; ++k) y += stackHeight(mixer, k);
    return y;
}
float lanesTotal(const Mixer* mixer, std::size_t n) noexcept { return laneOffset(mixer, n); }
// The lane at `y` (from the top of the first lane, scroll included), or -1 above or below all of them.
int laneAt(const Mixer* mixer, std::size_t n, float y) noexcept {
    if (y < 0.0f) return -1;
    float top = 0.0f;
    for (std::size_t k = 0; k < n; ++k) {
        top += stackHeight(mixer, k);
        if (y < top) return static_cast<int>(k);
    }
    return -1;
}
// Same, but above the first lane gives the first and below the last gives the last.
int laneNearest(const Mixer* mixer, std::size_t n, float y) noexcept {
    if (n == 0) return -1;
    const int k = laneAt(mixer, n, y);
    return k >= 0 ? k : (y < 0.0f ? 0 : static_cast<int>(n) - 1);
}

// busPaneFrac: the share of the room the user dragged the bus pane to (0 = automatic: its rows, at most half of the room).
// The strip between the two panes that can be grabbed to move it (a little wider than the gap itself).
RectPx splitterZone(const Geo& g) noexcept {
    if (g.busLanes.h <= 0.0f) return RectPx{};
    constexpr float extra = 3.0f;
    const float y = g.busLanes.y - TimelineWidget::kPaneGap - extra;
    return RectPx{g.heads.x, y, g.outer.x + g.outer.w - g.heads.x, TimelineWidget::kPaneGap + 2.0f * extra};
}

Geo computeGeo(RectPx b, std::size_t trackCount, float beatPx, const Mixer* mixer, float busPaneFrac = 0.0f) noexcept {
    constexpr float sb = TimelineWidget::kScrollbarSize;
    Geo g{};

    g.outer = RectPx{
        b.x + TimelineWidget::kHeadW,
        b.y + TimelineWidget::kLanesTop,
        std::max(0.0f, b.w - TimelineWidget::kHeadW - 1.0f),
        std::max(0.0f, b.h - TimelineWidget::kLanesTop - 1.0f),
    };

    g.totalW = static_cast<float>(TimelineWidget::kBeats) * beatPx;
    // The track pane holds the tracks; the bus pane under it the return buses and the master (see Geo::busLanes).
    const std::size_t tracksHere = mixer != nullptr ? mixer->trackCount() : trackCount;
    g.totalH = lanesTotal(mixer, tracksHere);
    g.busBase = g.totalH;
    g.busTotalH = mixer != nullptr ? std::max(0.0f, lanesTotal(mixer, ownerCountOf(mixer)) - g.busBase) : 0.0f;

    // The vertical scrollbar is always there. The horizontal one only if the content is wider.
    const float viewW = std::max(0.0f, g.outer.w - sb);
    g.hasH = g.totalW > viewW;
    const float viewH = std::max(0.0f, g.outer.h - (g.hasH ? sb : 0.0f));

    // The bus pane is as tall as its rows, but never more than half of the room: then it scrolls.
    // (dragged: the bus pane is exactly that share of the room, whatever its rows need, so it follows a window resize)
    const float room = std::max(0.0f, viewH - TimelineWidget::kPaneGap);
    float busH = g.busTotalH > 0.0f ? std::min(g.busTotalH, std::floor(room * 0.5f)) : 0.0f;
    if (busPaneFrac > 0.0f && g.busTotalH > 0.0f) busH = std::floor(room * std::clamp(busPaneFrac, TimelineWidget::kMinPaneFrac, 1.0f - TimelineWidget::kMinPaneFrac));
    const float tracksH = busH > 0.0f ? viewH - busH - TimelineWidget::kPaneGap : viewH;

    g.lanes = RectPx{g.outer.x, g.outer.y, viewW, tracksH};
    g.marker = RectPx{g.outer.x, b.y + TimelineWidget::kTitleH, viewW, TimelineWidget::kMarkerH};
    g.ruler = RectPx{g.outer.x, g.marker.y + TimelineWidget::kMarkerH, viewW, TimelineWidget::kRulerH};
    g.loop = RectPx{g.outer.x, g.ruler.y + TimelineWidget::kRulerH, viewW, TimelineWidget::kLoopH};
    g.heads = RectPx{b.x, g.outer.y, TimelineWidget::kHeadW, tracksH};
    if (g.hasH) g.corner = RectPx{b.x + 1.0f, g.outer.y + viewH, TimelineWidget::kHeadW - 1.0f, sb};
    g.vbar = RectPx{g.outer.x + viewW, g.outer.y, std::min(sb, g.outer.w), tracksH};
    if (busH > 0.0f) {
        const float busY = g.outer.y + tracksH + TimelineWidget::kPaneGap;
        g.busLanes = RectPx{g.outer.x, busY, viewW, busH};
        g.busHeads = RectPx{b.x, busY, TimelineWidget::kHeadW, busH};
        g.busVbar = RectPx{g.outer.x + viewW, busY, std::min(sb, g.outer.w), busH};
    }
    if (g.hasH) g.hbar = RectPx{g.outer.x, g.outer.y + viewH, viewW, sb};

    g.maxScrollX = std::max(0.0f, g.totalW - viewW);
    g.maxScrollY = std::max(0.0f, g.totalH - tracksH);
    g.busMaxScrollY = std::max(0.0f, g.busTotalH - busH);
    return g;
}

// The draggable handle of a scrollbar.
struct Thumb {
    float start;
    float len;
};

Thumb thumbFor(float trackStart, float trackLen, float scroll, float maxScroll, float viewLen, float totalLen) noexcept {
    if (trackLen <= 0.0f) return Thumb{trackStart, 0.0f};
    if (maxScroll <= 0.0f || totalLen <= 0.0f) return Thumb{trackStart, trackLen};   // nothing to scroll: fills the track
    const float len = std::clamp(trackLen * viewLen / totalLen, std::min(12.0f, trackLen), trackLen);
    const float range = trackLen - len;
    return Thumb{trackStart + (scroll / maxScroll) * range, len};
}

// ---- Drawing helpers. Everything is cut off at `clip`, so nothing leaks out of its panel. ----

bool intersect(RectPx a, RectPx b, RectPx& out) noexcept {
    const float x0 = std::max(a.x, b.x);
    const float y0 = std::max(a.y, b.y);
    const float x1 = std::min(a.x + a.w, b.x + b.w);
    const float y1 = std::min(a.y + a.h, b.y + b.h);
    if (x1 <= x0 || y1 <= y0) return false;
    out = RectPx{x0, y0, x1 - x0, y1 - y0};
    return true;
}

struct Painter {
    QuadBatch& batch;
    int vw;
    int vh;

    // Solid rectangle, snapped to whole pixels, cut off at `clip`.
    void fill(RectPx r, const RectPx& clip, ColorRgb c) const noexcept {
        const float x0 = std::floor(r.x);
        const float y0 = std::floor(r.y);
        const float x1 = std::floor(r.x + r.w + 0.5f);
        const float y1 = std::floor(r.y + r.h + 0.5f);
        RectPx cut{};
        if (!intersect(RectPx{x0, y0, x1 - x0, y1 - y0}, clip, cut)) return;
        const RectNdc ndc = toNdc(cut, vw, vh);
        batch.addQuad(ndc.left, ndc.bottom, ndc.right, ndc.top, c.r, c.g, c.b);
    }

    // The same, see-through: `alpha` 1 = solid, 0 = nothing (the quad batch blends it).
    void fillAlpha(RectPx r, const RectPx& clip, ColorRgb c, float alpha) const noexcept {
        const float x0 = std::floor(r.x);
        const float y0 = std::floor(r.y);
        const float x1 = std::floor(r.x + r.w + 0.5f);
        const float y1 = std::floor(r.y + r.h + 0.5f);
        RectPx cut{};
        if (!intersect(RectPx{x0, y0, x1 - x0, y1 - y0}, clip, cut)) return;
        const RectNdc ndc = toNdc(cut, vw, vh);
        batch.addQuad(ndc.left, ndc.bottom, ndc.right, ndc.top, c.r, c.g, c.b, alpha);
    }

    // Rectangle border, 1 pixel. Each edge is cut separately, so a box that is half
    // scrolled out of view only shows the edges that are really visible.
    void outline(RectPx r, const RectPx& clip, ColorRgb c) const noexcept {
        if (r.w <= 0.0f || r.h <= 0.0f) return;

        const float xLeft = std::floor(r.x);
        const float xRight = std::max(xLeft, std::floor(r.x + r.w + 0.5f) - 1.0f);
        const float yTop = std::floor(r.y);
        const float yBottom = std::max(yTop, std::floor(r.y + r.h + 0.5f) - 1.0f);

        // Top and bottom 1px horizontal edges
        fill(RectPx{xLeft, yTop, xRight - xLeft + 1.0f, 1.0f}, clip, c);
        if (yBottom > yTop) {
            fill(RectPx{xLeft, yBottom, xRight - xLeft + 1.0f, 1.0f}, clip, c);
        }

        // Left and right 1px vertical edges
        const float innerY = yTop + 1.0f;
        const float innerH = std::max(0.0f, yBottom - innerY);
        if (innerH > 0.0f) {
            fill(RectPx{xLeft, innerY, 1.0f, innerH}, clip, c);
            if (xRight > xLeft) {
                fill(RectPx{xRight, innerY, 1.0f, innerH}, clip, c);
            }
        }
    }
};

struct TextPainter {
    const Painter& paint;
    const FontAtlas& font;
    std::vector<GlyphQuadPx>& scratch;

    // Text whose top-left corner is at (x, top).
    void text(const char* s, float x, float top, const RectPx& clip, ColorRgb c) const noexcept {
        emitTextPx(paint.batch, font, s, x, top + font.ascent(), paint.vw, paint.vh, c.r, c.g, c.b, scratch, &clip);
    }

    // Text centred inside `area`.
    void centred(const char* s, RectPx area, const RectPx& clip, ColorRgb c) const noexcept {
        const float w = font.measureTextWidth(s);
        const float lineH = font.ascent() - font.descent();   // descent is negative
        text(s, std::floor(area.x + (area.w - w) / 2.0f), std::floor(area.y + (area.h - lineH) / 2.0f), clip, c);
    }
};

// Helper for crisp 1px vertical or horizontal hairlines
void fillHairlineV(const Painter& paint, float x, float y, float h, const RectPx& clip, ColorRgb c)
noexcept {
    paint.fill(RectPx{std::floor(x), std::floor(y), 1.0f, std::floor(y + h + 0.5f) - std::floor(y)}, clip, c);
}

void fillHairlineH(const Painter& paint, float x, float y, float w, const RectPx& clip, ColorRgb c)
noexcept {
    paint.fill(RectPx{std::floor(x), std::floor(y), std::floor(x + w + 0.5f) - std::floor(x), 1.0f}, clip, c);
}

// The wave picture inside a clip: one thin bar every 2 pixels, as tall as the loudest sound there.
void drawWaveform(
    const Painter& paint,
    const AudioClip& clip,
    float left,
    float right,
    float top,
    float bottom,
    double framesPerPixel,
    const RectPx& visible
) noexcept {
    if (!clip.data || clip.lengthFrames == 0) return;

    const float middle = (top + bottom) / 2.0f;
    const float half = (bottom - top) / 2.0f - 4.0f;
    const std::size_t sourceEnd = clip.sourceOffsetFrame + clip.lengthFrames;

    // Only the columns that are on screen. Columns sit at left+2, left+4, ... so they don't flicker when scrolling.
    constexpr float kColStepPx = 3.0f;
    const float firstX = left + 2.0f;
    const float lastX = std::min(right - 2.0f, visible.x + visible.w);
    int k = static_cast<int>(std::max(0.0f, std::floor((visible.x - firstX) / kColStepPx)));

    for (float x = firstX + kColStepPx * static_cast<float>(k); x < lastX; x += kColStepPx) {
        const std::size_t first = clip.sourceOffsetFrame + static_cast<std::size_t>((x - left) * framesPerPixel);
        const std::size_t last = std::min(first + static_cast<std::size_t>(static_cast<double>(kColStepPx) * framesPerPixel), sourceEnd);
        if (first >= last) continue;

        const std::size_t step = std::max<std::size_t>(1, (last - first) / 64);
        float peak = 0.0f;
        for (std::size_t frame = first; frame < last; frame += step) {
            for (std::uint32_t ch = 0; ch < clip.data->channels(); ++ch)
                peak = std::max(peak, std::fabs(clip.data->sampleAt(frame, ch)));
        }

        // Follow the fade in / fade out, so the picture matches what is played.
        const std::size_t tl = clip.timelineStartFrame + std::min(
            clip.lengthFrames - 1,
            static_cast<std::size_t>((x - left) * framesPerPixel));
        peak *= clip.envelopeGainAtTimelineFrame(tl) * clip.safeGain();   // the clip's gain too (a loud clip draws full height)

        const float clampedPeak = std::min(peak, 1.0f);
        const float shaped = std::pow(clampedPeak, 0.85f);
        const float h = shaped * std::max(0.0f, half - 1.0f) + 0.5f;
        fillHairlineV(paint, x, middle - h, 2.0f * h, visible, theme::kShade);
    }
}

// The picture inside a MIDI clip: one small bar per note, pitch going up the clip. Only the notes
// the clip actually plays (offset .. offset + length) are shown.
void drawMidiNotes(
    const Painter& paint,
    const MidiClipInstance& inst,
    const MidiPattern* pattern,
    RectPx area,
    float clipLeftX,
    float beatPx,
    const RectPx& visible
) noexcept {
    RectPx drawIn{};
    if (pattern == nullptr || !intersect(area, visible, drawIn)) return;

    const double from = inst.offsetBeats;
    const double to = inst.offsetBeats + inst.lengthBeats;

    int lowest = 127;
    int highest = 0;
    for (const MidiNote& n : pattern->notes()) {
        if (n.durationBeats <= 0.0 || n.startBeat + n.durationBeats <= from || n.startBeat >= to) continue;
        const int p = static_cast<int>(n.pitch) + inst.transpose;
        if (p < 0 || p > 127) continue;   // playback leaves it out too
        lowest = std::min(lowest, p);
        highest = std::max(highest, p);
    }
    if (lowest > highest) return;   // nothing to show

    // Keep a few semitones of range so a clip with one pitch does not get one giant bar.
    int span = highest - lowest + 1;
    constexpr int kMinSpan = 12;
    if (span < kMinSpan) {
        lowest = std::max(0, lowest - (kMinSpan - span) / 2);
        span = kMinSpan;
    }
    const float usableH = std::max(1.0f, area.h - 4.0f);
    const float rowH = std::clamp(std::floor(usableH / static_cast<float>(span)), 1.0f, 4.0f);
    const float bottom = area.y + area.h - 2.0f;

    for (const MidiNote& n : pattern->notes()) {
        if (n.durationBeats <= 0.0) continue;
        const int p = static_cast<int>(n.pitch) + inst.transpose;
        if (p < 0 || p > 127) continue;
        const double s = std::max(n.startBeat, from);
        const double e = std::min(n.startBeat + n.durationBeats, to);
        if (e <= s) continue;

        const float x = clipLeftX + static_cast<float>(s - from) * beatPx;
        const float w = std::max(1.0f, static_cast<float>(e - s) * beatPx - 1.0f);
        if (x + w < drawIn.x || x > drawIn.x + drawIn.w) continue;   // off screen

        const float y = bottom - static_cast<float>(p - lowest + 1) * rowH;
        paint.fill(RectPx{x, y, w, std::max(1.0f, rowH - (rowH > 2.0f ? 1.0f : 0.0f))}, drawIn,
                   theme::kShade);
    }
}

// Shaded corner and curve for a clip's fade in / fade out. One column per pixel.
void drawFades(
    const Painter& paint,
    const AudioClip& clip,
    float x1,
    float x2,
    float areaTop,
    float areaBottom,
    double framesPerPixel,
    const RectPx& visible
) noexcept {
    if (clip.lengthFrames == 0 || (clip.fadeInFrames == 0 && clip.fadeOutFrames == 0)) return;
    const float areaH = areaBottom - areaTop;
    if (areaH <= 2.0f) return;

    const auto column = [&](float x, float prevY, float& outY) {
        const double rel = static_cast<double>(x - x1) * framesPerPixel;
        const std::size_t tl = clip.timelineStartFrame +
            std::min<std::size_t>(clip.lengthFrames - 1, static_cast<std::size_t>(std::max(0.0, rel)));
        const float gain = clip.envelopeGainAtTimelineFrame(tl);
        const float y = std::floor(areaBottom - 1.0f - gain * (areaH - 2.0f));
        outY = y;
        paint.fill(RectPx{x, areaTop, 1.0f, y - areaTop}, visible, theme::kGrid);          // faded-away part
        const float y0 = std::min(y, prevY < 0.0f ? y : prevY);
        const float y1 = std::max(y, prevY < 0.0f ? y : prevY);
        paint.fill(RectPx{x, y0, 1.0f, y1 - y0 + 1.0f}, visible, theme::kInk);              // the curve
    };

    const float inEnd = x1 + static_cast<float>(static_cast<double>(clip.fadeInFrames) / framesPerPixel);
    const float outStart = x2 - static_cast<float>(static_cast<double>(clip.fadeOutFrames) / framesPerPixel);

    float prevY = -1.0f;
    for (float x = std::max(std::floor(x1) + 1.0f, std::floor(visible.x)); x < inEnd && x < x2 - 1.0f && x < visible.x + visible.w; x += 1.0f) {
        column(x, prevY, prevY);
    }
    prevY = -1.0f;
    for (float x = std::max(std::floor(outStart), std::max(std::floor(x1) + 1.0f, std::floor(visible.x))); x < x2 - 1.0f && x < visible.x + visible.w; x += 1.0f) {
        column(x, prevY, prevY);
    }
}

// ---- Automation lanes under a track ----
constexpr float kAutoPadY = 9.0f;     // room above 100 % and below 0 % in a lane row
constexpr float kAutoStripH = kAutoPadY - 1.0f;   // the strip along the top of a lane row where its items are
constexpr double kAutoItemBeats = 4.0;            // how long a new item is
constexpr float kAutoPointS = 7.0f;   // the square on a point

ColorRgb mixColour(ColorRgb a, ColorRgb b, float t) noexcept {
    return ColorRgb{a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}

// The plot of a lane inside its row: where 100 % and 0 % are.
RectPx autoPlot(RectPx row) noexcept { return RectPx{row.x, row.y + kAutoPadY, row.w, row.h - 2.0f * kAutoPadY}; }

// Where a value is drawn inside a lane's plot, and the value for a mouse y: the same maths both ways.
float autoYOf(RectPx plot, const AutomationTargetInfo& info, float v) noexcept {
    const float range = info.maxValue - info.minValue;
    if (!(range > 0.0f)) return plot.y + plot.h;
    const float f = std::clamp((v - info.minValue) / range, 0.0f, 1.0f);
    return std::floor(plot.y + plot.h * (1.0f - f));
}
float autoValueAtY(RectPx plot, const AutomationTargetInfo& info, float y) noexcept {
    const float f = plot.h > 0.0f ? std::clamp(1.0f - (y - plot.y) / plot.h, 0.0f, 1.0f) : 0.0f;
    float v = info.minValue + f * (info.maxValue - info.minValue);
    if (info.toggle) v = v >= 0.5f * (info.minValue + info.maxValue) ? info.maxValue : info.minValue;   // on or off
    return v;
}

constexpr float kAutoGrabPx = 7.0f;   // how close the mouse must be to a point to take it

// The point under the mouse, or -1.
int autoPointAt(const AutomationLane& lane, const AutomationTargetInfo& info, RectPx row, float originX, float beatPx,
                float mx, float my) noexcept {
    if (my < row.y + kAutoStripH) return -1;   // (the strip is for items)
    const RectPx plot = autoPlot(row);
    int best = -1;
    float bestD = kAutoGrabPx * kAutoGrabPx + 1.0f;
    for (std::size_t i = 0; i < lane.points().size(); ++i) {
        const AutomationPoint& pt = lane.points()[i];
        if (lane.coveredByItem(pt.beat)) continue;   // (an item hides the lane's own points)
        const float dx = originX + static_cast<float>(pt.beat) * beatPx - mx;
        const float dy = autoYOf(plot, info, pt.value) - my;
        if (std::fabs(dx) > kAutoGrabPx || std::fabs(dy) > kAutoGrabPx) continue;
        const float d = dx * dx + dy * dy;
        if (d < bestD) { bestD = d; best = static_cast<int>(i); }
    }
    return best;
}

// The bend handle of the segment that starts at point `i`: halfway along it in time, on the curve. False when the
// segment has none (a staircase, a flat one, or the last point).
bool autoHandlePos(const AutomationLane& lane, const AutomationTargetInfo& info, RectPx plot, float originX, float beatPx,
                   std::size_t i, float& x, float& y) noexcept {
    const auto& pts = lane.points();
    if (info.toggle) return false;   // (a switch only steps: no bend, whatever shape a point was saved with)
    if (i + 1 >= pts.size() || pts[i].shape == AutomationShape::Hold || pts[i].value == pts[i + 1].value) return false;
    const double mid = 0.5 * (pts[i].beat + pts[i + 1].beat);
    if (lane.coveredByItem(mid)) return false;
    x = std::floor(originX + static_cast<float>(mid) * beatPx);
    y = autoYOf(plot, info, lane.valueAtBeat(mid));
    return true;
}
constexpr float kAutoHandleS = 5.0f;   // drawn size
// The segment whose handle is under the mouse, or -1.
int autoHandleAt(const AutomationLane& lane, const AutomationTargetInfo& info, RectPx row, float originX, float beatPx,
                 float mx, float my) noexcept {
    if (my < row.y + kAutoStripH) return -1;
    const RectPx plot = autoPlot(row);
    for (std::size_t i = 0; i + 1 < lane.points().size(); ++i) {
        float x = 0.0f, y = 0.0f;
        if (!autoHandlePos(lane, info, plot, originX, beatPx, i, x, y)) continue;
        if (std::fabs(x - mx) <= kAutoGrabPx && std::fabs(y - my) <= kAutoGrabPx) return static_cast<int>(i);
    }
    return -1;
}
// The tension that puts the segment's middle at `frac` (0..1, how far from the start value towards the end value).
float autoTensionForMiddle(float frac) noexcept {
    frac = std::clamp(frac, 0.02f, 0.98f);
    const float p = std::log(frac) / std::log(0.5f);   // the middle is at 0.5^p
    return std::clamp(0.5f * std::log2(p), -1.0f, 1.0f);
}

// Which curve the mouse edits in a lane at a beat: the lane's own points, or the pattern of the item playing there.
// Only the first stretch of a pattern can be edited: over a repeat, or the part of a pattern an item cuts off,
// nothing can (`blocked`).
struct AutoCtx {
    bool blocked{false};
    std::uint32_t pattern{0};   // 0 = the lane's own points
    int item{-1};
    double shift{0.0};          // where the curve's beat 0 is on the timeline
    double length{0.0};         // the pattern's length
};
AutoCtx autoCtxAt(const AutomationLane& lane, double beat) noexcept {
    AutoCtx c;
    const int ii = lane.itemIndexAt(beat);
    if (ii < 0) return c;
    const AutomationItem& item = lane.items()[static_cast<std::size_t>(ii)];
    const AutomationPattern* p = lane.findPattern(item.pattern);
    c.item = ii;
    if (p == nullptr) { c.blocked = true; return c; }
    c.pattern = p->id;
    c.shift = item.start;
    c.length = p->length;
    c.blocked = beat >= item.start + p->length;
    return c;
}
// A pattern's points as a lane of their own, so that the point editing above works on them too.
AutomationLane autoPatternCurve(const AutomationLane& lane, std::uint32_t pattern) {
    AutomationLane curve;
    if (const AutomationPattern* p = lane.findPattern(pattern)) {
        for (const AutomationPoint& pt : p->points) curve.insertPoint(pt);
    }
    return curve;
}

// The "x" at the right of a lane's name, and the "+ lane" button on the row under the lanes.
RectPx autoRemoveRect(float headsX, float rowTop) noexcept {
    return RectPx{headsX + TimelineWidget::kHeadW - 8.0f - 14.0f, rowTop + 4.0f, 14.0f, 14.0f};
}
RectPx autoArmRect(float headsX, float rowTop) noexcept {   // "R": record-arm, left of the "x"
    const RectPx x = autoRemoveRect(headsX, rowTop);
    return RectPx{x.x - x.w - 4.0f, x.y, x.w, x.h};
}
RectPx busAutoButtonRect(float headsX, float rowTop) noexcept {   // the "A" button on a return bus's row
    return RectPx{headsX + TimelineWidget::kHeadW - 8.0f - 18.0f, rowTop + (TimelineWidget::kBusRowH - 18.0f) * 0.5f, 18.0f, 18.0f};
}
RectPx autoAddRect(float headsX, float rowTop) noexcept { return RectPx{headsX + 10.0f, rowTop + 2.0f, 62.0f, 18.0f}; }

// The knobs a track could still get a lane for: the fader, pan, mute, the sends and every knob of its effects,
// minus the ones that already have a lane.
struct AutoCandidate {
    AutomationTarget target;
    std::string label;
    float defaultValue{0.0f};
};
std::vector<AutoCandidate> autoCandidates(const Mixer& mixer, std::size_t owner) {
    std::vector<AutoCandidate> out;
    std::vector<std::string> taken;
    const bool bus = isBusOwner(mixer, owner);
    const FxChain& fx = bus ? mixer.returnBusAt(busSlotOf(mixer, owner)).fx : mixer.trackAt(owner).fx;
    for (const auto& e : rigAt(mixer, owner).entries()) taken.push_back(e.lane.targetParam());
    const auto add = [&](const AutomationTarget& target, const std::string& prefix) {
        const std::string id = target.toString();
        for (const std::string& s : taken) if (s == id) return;
        const AutomationTargetInfo info = infoAt(mixer, owner, target);
        if (info.valid) out.push_back(AutoCandidate{target, prefix + info.label, info.defaultValue});
    };
    add(AutomationTarget::simple(AutomationTarget::Kind::Gain), "");
    add(AutomationTarget::simple(AutomationTarget::Kind::Pan), "");
    add(AutomationTarget::simple(AutomationTarget::Kind::Mute), "");
    if (!bus && mixer.trackAt(owner).isMidi()) {   // (a MIDI track's pedal and wheels)
        add(AutomationTarget::simple(AutomationTarget::Kind::Sustain), "");
        add(AutomationTarget::simple(AutomationTarget::Kind::PitchBend), "");
        add(AutomationTarget::simple(AutomationTarget::Kind::ModWheel), "");
    }
    if (!bus) {   // (a return bus has no sends)
        const MixerTrack& t = mixer.trackAt(owner);
        for (std::size_t i = 0; i < std::min(t.sendSlots, kMaxSendsPerTrack); ++i) add(AutomationTarget::sendLevel(static_cast<int>(i)), "");
    }
    for (std::size_t slot = 0; slot < kMaxFxSlots; ++slot) {
        const AudioEffect* e = fx.at(slot);
        if (e == nullptr) continue;
        for (std::size_t p = 0; p < e->paramCount(); ++p) {
            add(AutomationTarget::fxParam(static_cast<int>(slot), e->typeKey(), e->paramInfo(p).name), "FX " + std::to_string(slot + 1) + " ");
        }
        if (std::strcmp(e->typeKey(), "clap") == 0) {   // a CLAP plugin: the parameters it lets the host move
            auto* ce = static_cast<ClapEffect*>(const_cast<AudioEffect*>(e));
            if (!ce->isMissing()) {
                for (const ClapParamInfo& p : ce->params()) {
                    add(AutomationTarget::clapParam(static_cast<int>(slot), ce->pluginId(), p.id), "FX " + std::to_string(slot + 1) + " ");
                }
            }
        }
    }
    return out;
}

// Keeps the candidates whose label holds every word of `filter` (case ignored). An empty filter keeps all.
void filterCandidates(std::vector<AutoCandidate>& cands, const std::string& filter) {
    std::vector<std::string> words;
    std::string cur;
    for (const char ch : filter + ' ') {
        if (ch == ' ') { if (!cur.empty()) words.push_back(cur); cur.clear(); }
        else cur += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    if (words.empty()) return;
    std::erase_if(cands, [&](const AutoCandidate& c) {
        std::string label = c.label;
        for (char& ch : label) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        for (const std::string& w : words) if (label.find(w) == std::string::npos) return true;
        return false;
    });
}

// The "+ lane" list: where it is, for update() and render().
constexpr int kAutoPickRows = 12;
constexpr float kAutoPickRowH = 20.0f;
constexpr float kAutoPickW = 230.0f;
// (at least one row: "(no match)" shows there)
int autoPickVisible(std::size_t candidates) noexcept { return static_cast<int>(std::clamp<std::size_t>(candidates, 1, kAutoPickRows)); }
// The panel's first row is the search box; the lanes follow it.
RectPx autoPickPanel(const TimelineState& s, RectPx bounds, int visible) noexcept {
    const float h = static_cast<float>(visible + 1) * kAutoPickRowH;
    const float x = std::clamp(s.autoPickX, bounds.x, std::max(bounds.x, bounds.x + bounds.w - kAutoPickW));
    const float y = std::clamp(s.autoPickY, bounds.y, std::max(bounds.y, bounds.y + bounds.h - h));
    return RectPx{x, y, kAutoPickW, h};
}

// One lane: guide lines at 0 / 25 / 50 / 75 / 100 %, the curve with a soft fill under it, a square on every
// point. `view` is the part of the screen the lanes may draw in; `originX` is where beat 0 is.
void drawAutomationLane(const Painter& paint, const AutomationLane& lane, const AutomationTargetInfo& info,
                        RectPx row, const RectPx& view, float originX, float beatPx, ColorRgb tint, int hotPoint, int hotHandle,
                        int hotItem, std::uint32_t hotPattern,
                        const std::vector<std::vector<AutomationRecorder::Sample>>* takes, int beatsPerBar, bool showPoints) noexcept {
    paint.fill(row, view, theme::kPaper);
    const RectPx plot = autoPlot(row);
    for (int k = 0; k <= 4; ++k) {   // 100, 75, 50, 25, 0 %
        const float y = std::floor(plot.y + plot.h * static_cast<float>(k) / 4.0f);
        fillHairlineH(paint, row.x, y, row.w, view, k == 4 || k == 0 ? theme::kSoft : theme::kGrid);
    }
    // Beat lines over the whole height of the row, the same as in the clip lanes (bar lines stronger, only bars when zoomed
    // far out), so a point can be placed on a beat by eye. They are drawn first: the item bands and the fill under the
    // curve are half see-through, the bar at the top of an item and the curve cover them.
    {
        const int perBar = std::max(1, beatsPerBar);
        const int first = std::max(0, static_cast<int>(std::floor((view.x - originX) / beatPx)));
        const int last = std::min(TimelineWidget::kBeats, static_cast<int>(std::ceil((view.x + view.w - originX) / beatPx)));
        for (int beat = first; beat <= last; ++beat) {
            if (beatPx < 8.0f && beat % perBar != 0) continue;
            fillHairlineV(paint, originX + static_cast<float>(beat) * beatPx, row.y, row.h, view,
                          beat % perBar == 0 ? theme::kSoft : theme::kGrid);
        }
    }
    if (info.valid && info.maxValue > info.minValue && plot.h > 4.0f) {
        const float range = info.maxValue - info.minValue;
        // Items: a tinted band behind the curve where one plays, and a strip along the top of the row with a tick
        // where its pattern starts over.
        for (std::size_t k = 0; k < lane.items().size(); ++k) {
            const AutomationItem& item = lane.items()[k];
            const float ix0 = std::floor(originX + static_cast<float>(item.start) * beatPx);
            const float ix1 = std::floor(originX + static_cast<float>(lane.itemEnd(k)) * beatPx);
            if (ix1 < view.x || ix0 > view.x + view.w) continue;
            paint.fillAlpha(RectPx{ix0, plot.y, ix1 - ix0, plot.h}, view, tint, 0.18f);
            const RectPx strip{ix0, row.y + 1.0f, std::max(2.0f, ix1 - ix0), kAutoStripH - 1.0f};
            paint.fill(strip, view, mixColour(theme::kPaper, tint, 0.85f));
            paint.outline(strip, view, theme::kInk);
            if (const AutomationPattern* pat = lane.findPattern(item.pattern); pat != nullptr && pat->length > 0.0) {
                for (double b = item.start + pat->length; b < lane.itemEnd(k) - 1e-9; b += pat->length) {
                    paint.fill(RectPx{std::floor(originX + static_cast<float>(b) * beatPx), strip.y, 1.0f, strip.h}, view, theme::kInk);
                }
            }
        }
        const auto yOf = [&](float v) {
            const float f = std::clamp((v - info.minValue) / range, 0.0f, 1.0f);
            return std::floor(plot.y + plot.h * (1.0f - f));
        };
        constexpr float kFillAlpha = 0.5f;   // the fill under the curve: half see-through, the beat lines show in it
        const float x0 = std::max(view.x, row.x);
        const float x1 = std::min(view.x + view.w, row.x + row.w);
        float prevY = yOf(lane.valueAtBeat(static_cast<double>((std::floor(x0) - originX) / beatPx)));
        for (float px = std::floor(x0); px < x1; px += 1.0f) {
            const double beat = static_cast<double>((px - originX) / beatPx);
            const float y = yOf(lane.valueAtBeat(beat));
            paint.fillAlpha(RectPx{px, y, 1.0f, plot.y + plot.h - y}, view, tint, kFillAlpha);   // under the curve
            const float top = std::min(y, prevY);
            paint.fill(RectPx{px, top, 1.0f, std::fabs(y - prevY) + 2.0f}, view, theme::kInk);   // the line, 2 px thick
            prevY = y;
        }
        // What is being recorded right now (not in the lane yet): one 2 px line per take, in the "loud" colour.
        // Several reports in one pixel column become one vertical bar from the lowest to the highest.
        if (takes != nullptr) {
            for (const auto& take : *takes) {
                bool open = false;
                float col = 0.0f, lo = 0.0f, hi = 0.0f, lastY = 0.0f;
                const auto flush = [&] { paint.fill(RectPx{col, lo, 1.0f, hi - lo + 2.0f}, view, theme::kLoud); };
                for (const auto& [beat, value] : take) {
                    const float px = std::floor(originX + static_cast<float>(beat) * beatPx);
                    const float y = yOf(value);
                    if (open && px == col) {
                        lo = std::min(lo, y);
                        hi = std::max(hi, y);
                    } else {
                        if (open) flush();
                        col = px;
                        lo = std::min(y, open ? lastY : y);   // joined to the column before it
                        hi = std::max(y, open ? lastY : y);
                        open = true;
                    }
                    lastY = y;
                }
                if (open) flush();
            }
        }
        // The points and bend handles are only drawn on the selected lane (the graph alone keeps the others clean).
        if (showPoints) {
        // The points and bend handles of each item's pattern (its first stretch).
        for (std::size_t k = 0; k < lane.items().size(); ++k) {
            const AutomationItem& item = lane.items()[k];
            const AutomationPattern* pat = lane.findPattern(item.pattern);
            if (pat == nullptr) continue;
            const bool hot = static_cast<int>(k) == hotItem || (hotPattern != 0 && item.pattern == hotPattern);
            const float itemX = originX + static_cast<float>(item.start) * beatPx;
            const double visible = std::min(pat->length, lane.itemEnd(k) - item.start);
            int no = -1;
            for (const AutomationPoint& pt : pat->points) {
                ++no;
                if (pt.beat > visible) continue;
                const float x = std::floor(itemX + static_cast<float>(pt.beat) * beatPx);
                if (x < view.x - kAutoPointS || x > view.x + view.w + kAutoPointS) continue;
                const RectPx sq{x - std::floor(kAutoPointS * 0.5f), yOf(pt.value) - std::floor(kAutoPointS * 0.5f) + 1.0f, kAutoPointS, kAutoPointS};
                paint.fill(sq, view, hot && no == hotPoint ? theme::kInk : theme::kPaper);
                paint.outline(sq, view, theme::kInk);
            }
            const AutomationLane curve = autoPatternCurve(lane, item.pattern);
            for (std::size_t i = 0; i + 1 < curve.points().size(); ++i) {
                float hx = 0.0f, hy = 0.0f;
                if (!autoHandlePos(curve, info, plot, itemX, beatPx, i, hx, hy) || curve.points()[i + 1].beat > visible) continue;
                if (hx < view.x - kAutoHandleS || hx > view.x + view.w + kAutoHandleS) continue;
                const RectPx hr{hx - std::floor(kAutoHandleS * 0.5f), hy - std::floor(kAutoHandleS * 0.5f) + 1.0f, kAutoHandleS, kAutoHandleS};
                paint.fill(hr, view, hot && static_cast<int>(i) == hotHandle ? theme::kInk : tint);
                paint.outline(hr, view, theme::kInk);
            }
        }
        const bool baseHot = hotItem < 0 && hotPattern == 0;
        int pointNo = -1;
        for (const AutomationPoint& pt : lane.points()) {
            ++pointNo;
            if (lane.coveredByItem(pt.beat)) continue;   // (hidden under an item)
            const float x = std::floor(originX + static_cast<float>(pt.beat) * beatPx);
            if (x < view.x - kAutoPointS || x > view.x + view.w + kAutoPointS) continue;
            const RectPx sq{x - std::floor(kAutoPointS * 0.5f), yOf(pt.value) - std::floor(kAutoPointS * 0.5f) + 1.0f, kAutoPointS, kAutoPointS};
            paint.fill(sq, view, baseHot && pointNo == hotPoint ? theme::kInk : theme::kPaper);   // the point under the mouse is filled
            paint.outline(sq, view, theme::kInk);
        }
        // The bend handles (small, round-ish): drag one up or down to bend its segment; double-click resets it.
        for (std::size_t i = 0; i + 1 < lane.points().size(); ++i) {
            float hx = 0.0f, hy = 0.0f;
            if (!autoHandlePos(lane, info, plot, originX, beatPx, i, hx, hy)) continue;
            if (hx < view.x - kAutoHandleS || hx > view.x + view.w + kAutoHandleS) continue;
            const RectPx hr{hx - std::floor(kAutoHandleS * 0.5f), hy - std::floor(kAutoHandleS * 0.5f) + 1.0f, kAutoHandleS, kAutoHandleS};
            paint.fill(hr, view, baseHot && static_cast<int>(i) == hotHandle ? theme::kInk : tint);
            paint.outline(hr, view, theme::kInk);
        }
        }
    }
    fillHairlineH(paint, row.x, row.y + row.h - 1.0f, row.w, view, theme::kSoft);
}

// ---- Track header controls (record-arm, mute, solo, automation lanes) ----
constexpr float kBtnS = 18.0f;      // square button size
constexpr float kBtnGap = 4.0f;
constexpr float kMeterBarH = 7.0f;  // one channel bar
constexpr float kMeterGap = 2.0f;   // gap between L and R

void drawHeaderButton(const Painter& paint, const TextPainter& words, RectPx r, const RectPx& clip,
                      const char* label, bool on) noexcept {
    paint.fill(r, clip, on ? theme::kInk : theme::kPaper);
    paint.outline(r, clip, theme::kInk);
    if (label != nullptr) words.centred(label, r, clip, on ? theme::kPaper : theme::kInk);
}

// Record-arm button: a round dot from the icon atlas. Grey when off, red in an ink frame when the track is armed
// (a MIDI track cannot record audio: its dot stays grey).
void drawRecordDot(const Painter& paint, const IconAtlas& icons, RectPx r, const RectPx& clip, bool armed) noexcept {
    paint.fill(r, clip, theme::kPaper);
    paint.outline(r, clip, armed ? theme::kInk : theme::kSoft);
    icons.drawInSlot(paint.batch, IconId::Record, r, clip, paint.vw, paint.vh, armed ? theme::kLoud : theme::kSoft);   // (cut at the clip, else it shows above a scrolled list)
}

// Track header button geometry, shared by render() and update() so clicks match the drawing.
// which: 0 = record-arm, 1 = mute, 2 = solo, 3 = automation lanes
constexpr float kHeadPadLeftC = 10.0f;

// The colour of a clip's body (drawn half see-through): the track's colour, or paper for a track without one.
ColorRgb clipBodyColour(const Mixer& mixer, std::size_t track) noexcept {
    const std::uint8_t col = mixer.trackAt(track).colour;
    return (col > 0 && col < kTrackColourCount) ? kTrackColours[col] : theme::kPaper;
}

// Fill for a clip's title bar: the track's colour, or grey for a track without one.
ColorRgb trackHeaderColour(const Mixer& mixer, std::size_t track) noexcept {
    const std::uint8_t col = mixer.trackAt(track).colour;
    return (col > 0 && col < kTrackColourCount) ? kTrackColours[col] : theme::kGrid;
}
RectPx headButtonRect(float heads_x, float laneTop, float laneH, int which) noexcept {
    const float rowY = laneTop + laneH - kBtnS - 8.0f;
    const float x = heads_x + kHeadPadLeftC + static_cast<float>(which) * (kBtnS + kBtnGap);
    return RectPx{x, rowY, kBtnS, kBtnS};
}

constexpr float kFoldW = 22.0f;   // room the fold arrow takes at the right end of the name

// The fold arrow of a track header, at the right end of the name row.
RectPx foldArrowRect(float heads_x, float laneTop) noexcept {
    return RectPx{heads_x + TimelineWidget::kHeadW - 8.0f - 14.0f, laneTop + 6.0f, 14.0f, 14.0f};
}

// A small triangle: pointing right when the lane is folded, down when it is open.
void drawFoldArrow(const Painter& paint, RectPx r, const RectPx& clip, bool collapsed, ColorRgb c) noexcept {
    const float cx = std::floor(r.x + r.w * 0.5f);
    const float cy = std::floor(r.y + r.h * 0.5f);
    for (int k = 0; k < 4; ++k) {
        const float len = 7.0f - 2.0f * static_cast<float>(k);
        const float half = std::floor(len * 0.5f);
        if (collapsed) paint.fill(RectPx{cx - 2.0f + static_cast<float>(k), cy - half, 1.0f, len}, clip, c);
        else           paint.fill(RectPx{cx - half, cy - 2.0f + static_cast<float>(k), len, 1.0f}, clip, c);
    }
}

void drawHeaderBar(const Painter& paint, RectPx r, float level, const RectPx& clip) noexcept {
    const float v = (std::isfinite(level) && level > 0.0f) ? std::min(level, 1.0f) : 0.0f;
    paint.fill(r, clip, theme::kPaper);
    if (v > 0.0f) {
        paint.fill(RectPx{r.x, r.y, std::floor((r.w) * v), r.h}, clip,
                   v > 0.9f ? theme::kLoud : theme::kShade);
    }
    paint.outline(r, clip, theme::kInk);
}

bool isTrackRemoved(const Mixer* mixer, std::size_t index) noexcept {
    return mixer != nullptr && index < mixer->trackCount() && mixer->trackAt(index).isRemoved();
}

// How many MIDI clips play this pattern, on all tracks that are still there.
std::size_t patternUseCount(const Mixer& mixer, std::uint32_t patternId) noexcept {
    std::size_t n = 0;
    for (std::size_t i = 0; i < mixer.trackCount(); ++i) {
        const MixerTrack& t = mixer.trackAt(i);
        if (t.isRemoved() || !t.isMidi()) continue;
        for (const MidiClipInstance& inst : t.midi->instances()) {
            if (inst.patternId == patternId) ++n;
        }
    }
    return n;
}

// A new pattern with a copy of `source`'s notes. Returns kNoPattern when the store is full.
// The new pattern stays in the store even if the clip using it is deleted or the action undone.
std::uint32_t clonePattern(MidiPatternStore& store, std::uint32_t source) {
    return store.clone(source);
}

} // namespace

// ---- Input ----

void TimelineWidget::update(
    TimelineState& s,
    const MouseInputState& m,
    float dtSec,
    RectPx bounds,
    Transport& transport,
    unsigned int sampleRate,
    std::size_t trackCount,
    Mixer* mixer,
    UndoStack* undo,
    MidiPatternStore* patterns
) noexcept {
    // The snap list, while it is open, gets the mouse first: a click picks a row or closes it, and goes no further.
    s.snapHot = -1;
    if (s.snapOpen) {
        const TitleBar tb = titleBar(bounds);
        if (tb.snapButton.w <= 0.0f || m.deselectPressed) s.snapOpen = false;
        for (int i = 0; i < kSnapChoices && s.snapOpen; ++i) {
            if (pointInRect(tb.snapList[i], m.x, m.y)) s.snapHot = i;
        }
        if (s.snapOpen && (m.leftPressed || m.rightPressed)) {
            if (m.leftPressed && s.snapHot >= 0) s.snapIndex = s.snapHot;
            s.snapOpen = false;
            s.snapHot = -1;
            return;
        }
    }

    // Clip editing works in frames; the screen is in pixels (s.pxPerBeat per beat).
    const double sr = sampleRate > 0 ? static_cast<double>(sampleRate) : 48000.0;

    // Never shorter than 0.25 beat, and never shorter than the engine's minimum loop.
    const double minRegion = std::max(kMinRegionBeats,
                                      transport.framesToBeats(Transport::kMinLoopFrames, sr) + 0.001);

    const double framesPerBeat = sr * 60.0 / std::max(20.0, transport.bpm());

    // Zoom: Ctrl + wheel, Ctrl + / Ctrl - / Ctrl 0. The point under the mouse stays where it is
    // (or the playhead, when the mouse is not over the lanes).
    s.pxPerBeat = std::clamp(s.pxPerBeat, kMinBeatPx, kMaxBeatPx);
    {
        float factor = 1.0f;
        if (m.ctrlHeld && m.wheelY != 0.0f && pointInRect(computeGeo(bounds, trackCount, s.pxPerBeat, mixer, s.busPaneFrac).outer, m.x, m.y)) {
            factor *= std::pow(kZoomStep, m.wheelY);
        }
        if (m.zoomInPressed) factor *= kZoomStep;
        if (m.zoomOutPressed) factor /= kZoomStep;
        float target = std::clamp(s.pxPerBeat * factor, kMinBeatPx, kMaxBeatPx);
        if (m.zoomResetPressed) target = kBeatPx;

        // The zoom slider (log scale: the same step feels the same at every zoom). Double-click resets.
        const RectPx slider = zoomSliderRect(bounds);
        if (s.drag == TimelineState::Drag::None && slider.w > 0.0f && m.leftPressed &&
            pointInRect(slider, m.x, m.y)) {
            if (m.leftDoubleClicked) target = kBeatPx;
            else s.zoomSliderDrag = true;
        }
        if (s.zoomSliderDrag) {
            if (!m.leftDown || m.leftReleased || slider.w <= 0.0f) {
                s.zoomSliderDrag = false;
            } else {
                const float run = std::max(1.0f, slider.w - kSliderHandleW);
                const float t = std::clamp((m.x - slider.x - kSliderHandleW * 0.5f) / run, 0.0f, 1.0f);
                target = kMinBeatPx * std::pow(kMaxBeatPx / kMinBeatPx, t);
            }
        }

        if (s.drag == TimelineState::Drag::None && target != s.pxPerBeat) {
            const Geo before = computeGeo(bounds, trackCount, s.pxPerBeat, mixer, s.busPaneFrac);
            const float oldScroll = std::clamp(s.scrollX, 0.0f, before.maxScrollX);
            float anchorX = 0.0f;       // offset inside the lanes
            double anchorBeat = 0.0;
            if (pointInRect(before.lanes, m.x, m.y) || pointInRect(before.ruler, m.x, m.y)) {
                anchorX = m.x - before.lanes.x;
                anchorBeat = static_cast<double>(anchorX + oldScroll) / static_cast<double>(s.pxPerBeat);
            } else {
                const double playBeat = transport.framesToBeats(transport.positionFrames(), sr);
                const float px = static_cast<float>(playBeat * static_cast<double>(s.pxPerBeat)) - oldScroll;
                if (px >= 0.0f && px <= before.lanes.w) {
                    anchorX = px;
                    anchorBeat = playBeat;
                } else {
                    anchorX = before.lanes.w * 0.5f;
                    anchorBeat = static_cast<double>(anchorX + oldScroll) / static_cast<double>(s.pxPerBeat);
                }
            }
            s.pxPerBeat = target;
            const Geo after = computeGeo(bounds, trackCount, s.pxPerBeat, mixer, s.busPaneFrac);
            s.scrollX = std::clamp(static_cast<float>(anchorBeat * static_cast<double>(target)) - anchorX,
                                   0.0f, after.maxScrollX);
            s.targetScrollX = s.scrollX;
        }
    }
    // Title-row toolbar: open the snap list, toggle follow.
    if (s.drag == TimelineState::Drag::None && !s.zoomSliderDrag && m.leftPressed) {
        const TitleBar tb = titleBar(bounds);
        if (tb.snapButton.w > 0.0f && pointInRect(tb.snapButton, m.x, m.y)) s.snapOpen = true;
        if (tb.follow.w > 0.0f && pointInRect(tb.follow, m.x, m.y)) {
            s.follow = !s.follow;
            s.followPaused = false;
        }
        if (tb.loop.w > 0.0f && pointInRect(tb.loop, m.x, m.y)) {
            if (s.hasLoop) {
                s.loopOn = !s.loopOn;
            } else if (s.hasSel) {
                s.addLoopFromSelection();
            } else {   // nothing selected: loop the bar the playhead is in
                const double bpb = std::max(1.0, static_cast<double>(transport.beatsPerBar()));
                const double playBeat = transport.framesToBeats(transport.positionFrames(), sr);
                s.loopStartBeat = std::floor(playBeat / bpb) * bpb;
                s.loopEndBeat = std::min(s.loopStartBeat + bpb, static_cast<double>(kBeats));
                s.hasLoop = true;
                s.loopOn = true;
            }
        }
    }
    s.snapIndex = std::clamp(s.snapIndex, 0, kSnapChoices - 1);

    // Keep the loop sane, then hand it to the audio side in frames (so a tempo change moves it
    // with the music).
    if (s.hasLoop) {
        s.loopStartBeat = std::clamp(s.loopStartBeat, 0.0, static_cast<double>(kBeats) - minRegion);
        s.loopEndBeat = std::clamp(s.loopEndBeat, s.loopStartBeat + minRegion, static_cast<double>(kBeats));
    }
    transport.setLoop(transport.beatsToFrames(s.loopStartBeat, sr), transport.beatsToFrames(s.loopEndBeat, sr),
                      s.hasLoop && s.loopOn);

    const float beatPx = s.pxPerBeat;
    const Geo g = computeGeo(bounds, trackCount, beatPx, mixer, s.busPaneFrac);

    const std::size_t editTracks = (mixer != nullptr) ? std::min(trackCount, mixer->trackCount()) : 0;
    const float scrollXc = std::clamp(s.scrollX, 0.0f, g.maxScrollX);
    const float scrollYc = std::clamp(s.scrollY, 0.0f, g.maxScrollY);
    const float scrollYbc = std::clamp(s.scrollYb, 0.0f, g.busMaxScrollY);
    // Screen y where owner o's stack starts (its row, then its automation lanes under it): in the track pane for a
    // track, in the bus pane for a return bus or the master. Heads and lanes share y.
    const auto ownerTop = [&](std::size_t o) {
        const bool inBusPane = mixer != nullptr && o >= mixer->trackCount();
        return inBusPane ? g.busLanes.y - scrollYbc + laneOffset(mixer, o) - g.busBase
                         : g.lanes.y - scrollYc + laneOffset(mixer, o);
    };
    // The owner whose rows are under the point, in either pane (-1 = none).
    const auto ownerAt = [&](float mx, float my) -> int {
        if (mixer == nullptr) return -1;
        if (pointInRect(g.lanes, mx, my)) return laneAt(mixer, mixer->trackCount(), my - g.lanes.y + scrollYc);
        if (g.busLanes.h > 0.0f && pointInRect(g.busLanes, mx, my)) {
            const int k = laneAt(mixer, ownerCountOf(mixer), my - g.busLanes.y + scrollYbc + g.busBase);
            return k >= static_cast<int>(mixer->trackCount()) ? k : -1;
        }
        return -1;
    };
    const auto frameAtX = [&](float x) {
        return std::max(0.0, static_cast<double>(x - g.lanes.x + scrollXc) / beatPx * framesPerBeat);
    };
    const double snapStep = snapStepBeats(s.snapIndex, std::max(1.0, static_cast<double>(transport.beatsPerBar())));   // 0 = off
    const auto snapFrame = [&](double f) {
        if (snapStep <= 0.0) return static_cast<std::size_t>(std::max(0.0, f));
        const double step = framesPerBeat * snapStep;
        return static_cast<std::size_t>(std::max(0.0, std::round(f / step) * step));
    };
    const std::size_t maxFrame = static_cast<std::size_t>(framesPerBeat * static_cast<double>(kBeats));
    const auto beatAtX = [&](float x) {
        return std::max(0.0, static_cast<double>(x - g.lanes.x + scrollXc) / beatPx);
    };
    const auto snapBeat = [snapStep](double b) { return snapStep > 0.0 ? std::round(b / snapStep) * snapStep : b; };

    // The automation lane row under the mouse (lane < 0 = none): its track, its place on screen and what it controls.
    struct AutoHit {
        int track{-1};
        int lane{-1};
        RectPx row{};
        AutomationTargetInfo info{};
    };
    const float autoOriginX = g.lanes.x - scrollXc;
    const auto autoRowAt = [&](float mx, float my) {
        AutoHit h;
        if (mixer == nullptr) return h;
        const int ti = ownerAt(mx, my);
        if (ti < 0 || ownerGone(*mixer, static_cast<std::size_t>(ti))) return h;
        const std::size_t t = static_cast<std::size_t>(ti);
        const float rel = my - (ownerTop(t) + laneHeight(mixer, t));
        const auto& entries = rigAt(*mixer, t).entries();
        if (rel < 0.0f || autoHeight(mixer, t) <= 0.0f) return h;
        const std::size_t j = static_cast<std::size_t>(rel / kAutoRowH);
        if (j >= entries.size()) return h;
        h.track = ti;
        h.lane = static_cast<int>(j);
        h.row = RectPx{autoOriginX, ownerTop(t) + laneHeight(mixer, t) + static_cast<float>(j) * kAutoRowH,
                       g.totalW, kAutoRowH};
        h.info = infoAt(*mixer, t, entries[j].target);
        return h;
    };
    const AutoHit autoHit = autoRowAt(m.x, m.y);
    // The lane that shows its points may be gone (removed, or another project): then none is selected.
    if (s.autoSelTrack >= 0 && (mixer == nullptr || static_cast<std::size_t>(s.autoSelTrack) >= ownerCountOf(mixer) ||
                                s.autoSelLane < 0 ||
                                static_cast<std::size_t>(s.autoSelLane) >= rigAt(*mixer, static_cast<std::size_t>(s.autoSelTrack)).entries().size())) {
        s.autoSelTrack = s.autoSelLane = -1;
    }
    const bool autoEditable = autoHit.lane >= 0 && autoHit.info.valid;
    // One gesture, one undo step (without an undo stack the change is just applied).
    const auto commitAuto = [&](AutomationRig& rig, std::vector<AutomationLane> before, std::vector<AutomationLane> after, const char* label) {
        if (undo != nullptr) undo->execute(std::make_unique<SetAutomationCommand>(rig, std::move(before), std::move(after), label));
        else rig.publish(std::move(after));
    };

    // The "+ lane" list, while it is open, gets the mouse first: a click adds the lane under it, or closes the list.
    s.autoPickHot = -1;
    if (s.autoPickTrack >= 0) {
        const std::size_t pt = static_cast<std::size_t>(s.autoPickTrack);
        if (mixer == nullptr || ownerGone(*mixer, pt) || !openAt(*mixer, pt) || m.deselectPressed) {
            s.autoPickTrack = -1;
        } else {
            AutomationRig& rig = rigAt(*mixer, pt);
            const std::vector<AutoCandidate> all = autoCandidates(*mixer, pt);
            std::vector<AutoCandidate> cands = all;
            filterCandidates(cands, s.autoPickFilter);
            const int visible = autoPickVisible(cands.size());
            const int maxScroll = static_cast<int>(cands.size()) - visible;   // (negative when the list is short: clamped below)
            // (a plugin can have hundreds of parameters: a longer list scrolls faster)
            const int wheelStep = cands.size() > static_cast<std::size_t>(4 * kAutoPickRows) ? 4 : 1;
            if (m.wheelY != 0.0f) s.autoPickScroll += m.wheelY > 0.0f ? -wheelStep : wheelStep;
            s.autoPickScroll = std::clamp(s.autoPickScroll, 0, std::max(0, maxScroll));
            const RectPx panel = autoPickPanel(s, bounds, visible);
            const bool inSearchRow = pointInRect(RectPx{panel.x, panel.y, panel.w, kAutoPickRowH}, m.x, m.y);
            if (pointInRect(panel, m.x, m.y) && !inSearchRow) {
                const int row = static_cast<int>((m.y - panel.y) / kAutoPickRowH) - 1 + s.autoPickScroll;
                if (row >= 0 && static_cast<std::size_t>(row) < cands.size()) s.autoPickHot = row;
            }
            if (inSearchRow && (m.leftPressed || m.rightPressed)) return;   // a click in the search box keeps the list open
            // (an empty list stays open too, saying so: it closes on the next click or Esc)
            if (m.leftPressed || m.rightPressed) {
                if (m.leftPressed && s.autoPickHot >= 0) {
                    const AutoCandidate& c = cands[static_cast<std::size_t>(s.autoPickHot)];
                    const std::vector<AutomationLane> before = rig.lanesCopy();
                    std::vector<AutomationLane> after = before;
                    after.emplace_back(c.target.toString(), c.defaultValue);
                    commitAuto(rig, before, std::move(after), "Add Automation Lane");
                }
                s.autoPickTrack = -1;
                s.autoPickHot = -1;
                return;
            }
        }
    }

    // Which point is the mouse over (for the highlight)?
    s.autoHoverTrack = s.autoHoverLane = s.autoHoverPoint = s.autoHoverHandle = s.autoHoverItem = -1;
    if (autoEditable && s.drag == Drag::None) {
        const AutomationLane& base = rigAt(*mixer, static_cast<std::size_t>(autoHit.track)).entries()[static_cast<std::size_t>(autoHit.lane)].lane;
        const AutoCtx cx = autoCtxAt(base, beatAtX(m.x));
        s.autoHoverTrack = autoHit.track;
        s.autoHoverLane = autoHit.lane;
        if (!cx.blocked) {
            const AutomationLane curve = cx.pattern != 0 ? autoPatternCurve(base, cx.pattern) : base;
            const float ox = autoOriginX + static_cast<float>(cx.shift) * beatPx;
            s.autoHoverItem = cx.item;
            s.autoHoverPoint = autoPointAt(curve, autoHit.info, autoHit.row, ox, beatPx, m.x, m.y);
            if (s.autoHoverPoint < 0) s.autoHoverHandle = autoHandleAt(curve, autoHit.info, autoHit.row, ox, beatPx, m.x, m.y);
        }
    }

    // Right-click in a lane: on a point deletes it, on a segment steps its shape Linear -> Hold -> Smooth.
    if (m.rightPressed && s.drag == Drag::None && autoEditable && s.autoSelTrack == autoHit.track && s.autoSelLane == autoHit.lane) {
        AutomationRig& tr = rigAt(*mixer, static_cast<std::size_t>(autoHit.track));
        const std::vector<AutomationLane> before = tr.lanesCopy();
        std::vector<AutomationLane> after = before;
        AutomationLane& baseLane = after[static_cast<std::size_t>(autoHit.lane)];
        const bool onStrip = m.y < autoHit.row.y + kAutoStripH;
        const AutoCtx cx = onStrip ? AutoCtx{} : autoCtxAt(baseLane, beatAtX(m.x));
        AutomationLane patCurve = cx.pattern != 0 ? autoPatternCurve(baseLane, cx.pattern) : AutomationLane{};
        AutomationLane& lane = cx.pattern != 0 ? patCurve : baseLane;   // the curve under the mouse
        const double shift = cx.shift;
        const int pi = cx.blocked ? -1 : autoPointAt(lane, autoHit.info, autoHit.row, autoOriginX + static_cast<float>(shift) * beatPx, beatPx, m.x, m.y);
        const auto storeCurve = [&] { if (cx.pattern != 0) baseLane.setPatternPoints(cx.pattern, patCurve.points()); };
        if (!isBusOwner(*mixer, static_cast<std::size_t>(autoHit.track))) { s.selTrack = autoHit.track; s.selClip = -1; }
        if (cx.blocked) {
            // (over a repeat of a pattern: nothing to edit)
        } else if (onStrip) {
            // On the strip: an item there is taken off the lane.
            const int ii = lane.itemIndexAt(beatAtX(m.x));
            if (ii >= 0 && lane.removeItem(static_cast<std::size_t>(ii))) commitAuto(tr, before, std::move(after), "Delete Automation Item");
        } else if (pi >= 0) {
            lane.removePointIndex(static_cast<std::size_t>(pi));
            storeCurve();
            commitAuto(tr, before, std::move(after), "Delete Automation Point");
        } else if (!autoHit.info.toggle) {   // (a switch has only the staircase)
            const double b = beatAtX(m.x) - shift;
            const auto& pts = lane.points();
            std::size_t seg = pts.size();
            for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
                if (pts[i].beat <= b && b < pts[i + 1].beat) seg = i;
            }
            if (seg < pts.size()) {
                const AutomationShape cur = pts[seg].shape;
                lane.setShape(seg, cur == AutomationShape::Linear ? AutomationShape::Hold
                                   : cur == AutomationShape::Hold ? AutomationShape::Smooth : AutomationShape::Linear);
                storeCurve();
                commitAuto(tr, before, std::move(after), "Automation Shape");
            }
        }
    }

    // Forget a selection that no longer exists (track removed, list shortened).
    if (s.selTrack >= 0) {
        const std::size_t stIdx = static_cast<std::size_t>(s.selTrack);
        const bool trackOk = stIdx < editTracks && !isTrackRemoved(mixer, stIdx);
        std::size_t listSize = 0;
        if (trackOk) {
            const MixerTrack& st = mixer->trackAt(stIdx);
            listSize = st.isMidi() ? st.midi->instances().size() : st.track->clips().size();
        }
        const bool clipOk = trackOk && s.selClip >= 0 && static_cast<std::size_t>(s.selClip) < listSize;
        if (!trackOk) s.selTrack = -1;
        if (!clipOk) s.selClip = -1;
    }

    if (isClipDrag(s.drag) && s.dragSrcTrack >= 0 &&
        (static_cast<std::size_t>(s.dragSrcTrack) >= editTracks ||
         isTrackRemoved(mixer, static_cast<std::size_t>(s.dragSrcTrack)))) {
        s.drag = Drag::None;
        s.dragBefore.clear();
        s.midiBefore.clear();
        s.dragLists.clear();
        s.dragChanged = false;
    }

    s.targetScrollX = std::clamp(s.targetScrollX, 0.0f, g.maxScrollX);
    s.targetScrollY = std::clamp(s.targetScrollY, 0.0f, g.maxScrollY);
    s.targetScrollYb = std::clamp(s.targetScrollYb, 0.0f, g.busMaxScrollY);

    // Mouse wheel over the lanes or the names column: wheel scrolls up/down (the pane under the mouse), shift + wheel scrolls left/right
    const bool overNames = pointInRect(g.heads, m.x, m.y) || (g.busHeads.h > 0.0f && pointInRect(g.busHeads, m.x, m.y));
    if (!m.ctrlHeld && s.autoPickTrack < 0 && (pointInRect(g.outer, m.x, m.y) || overNames)) {
        // A notch moves at most a quarter of what is visible, so small windows don't jump.
        const float stepX = scrollStep(kWheelStepX, g.lanes.w);
        const bool overBusPane = g.busLanes.h > 0.0f && m.y >= g.busLanes.y - kPaneGap;
        if (overBusPane) {
            s.targetScrollYb = std::clamp(s.targetScrollYb - m.wheelY * scrollStep(kWheelStepY, g.busLanes.h), 0.0f, g.busMaxScrollY);
        } else {
            s.targetScrollY = std::clamp(s.targetScrollY - m.wheelY * scrollStep(kWheelStepY, g.lanes.h), 0.0f, g.maxScrollY);
        }
        s.targetScrollX = std::clamp(s.targetScrollX + m.wheelX * stepX, 0.0f, g.maxScrollX);
    }

    // Which track's name box is under the mouse? (-1 = none)
    const auto headRowAt = [&]() -> int {
        if (mixer == nullptr || !pointInRect(g.heads, m.x, m.y)) return -1;
        const int row = laneAt(mixer, editTracks, m.y - g.heads.y + scrollYc);
        if (row < 0 || isTrackRemoved(mixer, static_cast<std::size_t>(row))) return -1;
        return row;
    };

    // Right-click on a track name: select the track and ask for its menu.
    if (m.rightPressed && s.drag == Drag::None) {
        const int ti = headRowAt();
        if (ti >= 0) {
            s.selTrack = ti;
            s.selClip = -1;
            s.menuTrack = ti;
            s.menuX = m.x;
            s.menuY = m.y;
        }
    }

    // Right-click on the ruler or on empty lane space: ask for the region menu.
    if (m.rightPressed && s.drag == Drag::None) {
        bool empty = pointInRect(g.ruler, m.x, m.y) || pointInRect(g.marker, m.x, m.y) || pointInRect(g.loop, m.x, m.y);
        if (!empty && pointInRect(g.lanes, m.x, m.y) && !autoEditable) {
            empty = true;
            const int row = mixer != nullptr ? laneAt(mixer, editTracks, m.y - g.lanes.y + scrollYc) : -1;
            if (mixer != nullptr && row >= 0 &&
                !isTrackRemoved(mixer, static_cast<std::size_t>(row))) {
                const MixerTrack& tr = mixer->trackAt(static_cast<std::size_t>(row));
                if (tr.isMidi()) {
                    const double b = beatAtX(m.x);
                    for (const MidiClipInstance& c : tr.midi->instances()) {
                        if (b >= c.startBeat && b <= c.endBeat()) empty = false;
                    }
                } else {
                    const double f = frameAtX(m.x);
                    for (const AudioClip& c : tr.track->clips()) {
                        if (f >= static_cast<double>(c.timelineStartFrame) && f <= static_cast<double>(c.timelineEndFrame())) empty = false;
                    }
                }
            }
        }
        if (empty) {
            s.menuRegion = true;
            s.menuX = m.x;
            s.menuY = m.y;
        }
    }

    // A click away from the track being renamed ends the edit (the click still does its normal job).
    // A name edited in a mixer strip is that mixer's: only a click in the timeline ends it here
    // (a click in the docked mixer would otherwise end it before the mixer box saw the click).
    if (m.leftPressed && s.renameTrack >= 0 &&
        (s.renameInMixer ? pointInRect(bounds, m.x, m.y) : headRowAt() != s.renameTrack))
        s.renameCommit = true;

    // "- Track": UiMain removes the selected track.
    if (m.leftPressed && s.drag == TimelineState::Drag::None) {
        const RectPx rb = removeButtonRect(bounds);
        if (rb.w > 0.0f && pointInRect(rb, m.x, m.y)) s.removeRequest = true;
    }

    // M / S in a track header: one undo step each.
    const auto toggleMix = [&](MixerTrack& tr, SetTrackMixCommand::Kind kind) {
        const bool solo = kind == SetTrackMixCommand::Kind::Solo;
        const float was = (solo ? tr.isSolo() : tr.isMuted()) ? 1.0f : 0.0f;
        if (undo != nullptr) {
            undo->execute(std::make_unique<SetTrackMixCommand>(tr, kind, was, 1.0f - was));
        } else if (solo) {
            tr.setSolo(was == 0.0f);
        } else {
            tr.setMute(was == 0.0f);
        }
    };

    // A click in the name column on an open owner's (track's or return bus's) lane rows, `aTop` being where they start:
    // "R" / "T" / "W" arms the lane, "x" removes it, "+ lane" opens the list of knobs. True if the click was used.
    const auto autoHeadClick = [&](std::size_t o, float aTop) {
        AutomationRig& rig = rigAt(*mixer, o);
        const std::size_t nl = rig.entries().size();
        for (std::size_t j = 0; j < nl; ++j) {
            const float rowTop = aTop + static_cast<float>(j) * kAutoRowH;
            if (pointInRect(autoArmRect(g.heads.x, rowTop), m.x, m.y)) {
                // Off -> R (latch) -> T (touch) -> W (write) -> off. A view-like switch (not saved, no undo step).
                std::vector<AutomationLane> lanes = rig.lanesCopy();
                const AutomationRecordMode mode = lanes[j].recordMode();
                lanes[j].setRecordMode(mode == AutomationRecordMode::Off ? AutomationRecordMode::Latch
                                       : mode == AutomationRecordMode::Latch ? AutomationRecordMode::Touch
                                       : mode == AutomationRecordMode::Touch ? AutomationRecordMode::Write
                                                                             : AutomationRecordMode::Off);
                rig.publish(std::move(lanes));
                return true;
            }
            if (pointInRect(autoRemoveRect(g.heads.x, rowTop), m.x, m.y)) {
                const std::vector<AutomationLane> before = rig.lanesCopy();
                std::vector<AutomationLane> after = before;
                after.erase(after.begin() + static_cast<std::ptrdiff_t>(j));
                commitAuto(rig, before, std::move(after), "Remove Automation Lane");
                return true;
            }
        }
        const RectPx add = autoAddRect(g.heads.x, aTop + static_cast<float>(nl) * kAutoRowH);
        if (pointInRect(add, m.x, m.y)) {
            s.autoPickTrack = static_cast<int>(o);
            s.autoPickX = add.x;
            s.autoPickY = add.y + add.h;
            s.autoPickScroll = 0;
            s.autoPickFilter.clear();
            return true;
        }
        return false;
    };

    // What did the click land on?
    if (m.leftPressed && g.busLanes.h > 0.0f && pointInRect(splitterZone(g), m.x, m.y)) {
        if (m.leftDoubleClicked) s.busPaneFrac = 0.0f;   // double-click: back to automatic
        else s.drag = Drag::PaneSplit;
    } else if (m.leftPressed) {
        const bool inTrackHeads = pointInRect(g.heads, m.x, m.y);
        const bool inBusHeads = g.busHeads.h > 0.0f && pointInRect(g.busHeads, m.x, m.y);
        if (mixer != nullptr && (inTrackHeads || inBusHeads)) {
            // Mute / solo buttons in the track headers (the record dot sends armRequest). Anywhere
            // else in a header selects the track.
            bool onButton = false;
            const std::size_t n = inTrackHeads ? std::min(trackCount, mixer->trackCount()) : 0;
            for (std::size_t i = 0; i < n; ++i) {
                const float top = ownerTop(i);
                if (top + stackHeight(mixer, i) < g.heads.y || top > g.heads.y + g.heads.h) continue;
                auto& tr = mixer->trackAt(i);
                if (tr.isRemoved()) continue;

                // The bottom edge of the header: drag to change the lane height, double-click for the default.
                if (!tr.collapsed && std::fabs(m.y - (top + laneHeight(mixer, i))) <= TimelineWidget::kLaneGrabPx) {
                    if (m.leftDoubleClicked) {
                        tr.laneHeight = 0.0f;
                    } else {
                        s.drag = Drag::LaneResize;
                        s.resizeTrack = static_cast<int>(i);
                        s.resizeStartY = m.y;
                        s.resizeStartH = laneHeight(mixer, i);
                    }
                    onButton = true;
                    break;
                }

                // The fold arrow: collapse or expand this track's lane.
                if (pointInRect(foldArrowRect(g.heads.x, top), m.x, m.y)) {
                    tr.collapsed = !tr.collapsed;
                    onButton = true;
                    break;
                }
                if (tr.collapsed) continue;   // no buttons on a folded header

                if (pointInRect(headButtonRect(g.heads.x, top, laneHeight(mixer, i), 0), m.x, m.y)) {
                    s.armRequest = static_cast<int>(i);   // the record dot: UiMain arms or disarms it
                    onButton = true;
                    break;
                }
                if (pointInRect(headButtonRect(g.heads.x, top, laneHeight(mixer, i), 1), m.x, m.y)) {
                    toggleMix(tr, SetTrackMixCommand::Kind::Mute);
                    onButton = true;
                    break;
                }
                if (pointInRect(headButtonRect(g.heads.x, top, laneHeight(mixer, i), 2), m.x, m.y)) {
                    toggleMix(tr, SetTrackMixCommand::Kind::Solo);
                    onButton = true;
                    break;
                }
                if (pointInRect(headButtonRect(g.heads.x, top, laneHeight(mixer, i), 3), m.x, m.y)) {
                    tr.automationOpen = !tr.automationOpen;   // show / hide the automation lanes
                    onButton = true;
                    break;
                }
                if (tr.automationOpen && autoHeadClick(i, top + laneHeight(mixer, i))) {
                    onButton = true;
                    break;
                }
            }
            // The return buses' rows under the tracks: the "A" button, and the lane buttons of an open bus.
            if (!onButton && inBusHeads) {
                for (std::size_t o = mixer->trackCount(); o < ownerCountOf(mixer); ++o) {
                    const float top = ownerTop(o);
                    if (top + stackHeight(mixer, o) < g.busHeads.y || top > g.busHeads.y + g.busHeads.h) continue;
                    if (pointInRect(busAutoButtonRect(g.heads.x, top), m.x, m.y)) {
                        bool& open = openAt(*mixer, o);
                        open = !open;
                        onButton = true;
                        break;
                    }
                    if (openAt(*mixer, o) && autoHeadClick(o, top + laneHeight(mixer, o))) {
                        onButton = true;
                        break;
                    }
                }
            }
            const int ti = onButton ? -1 : headRowAt();
            if (ti >= 0) {
                s.selTrack = ti;
                s.selClip = -1;
                if (m.leftDoubleClicked && s.renameTrack != ti) { s.renameRequest = ti; s.renameInMixer = false; }   // double-click on the name: rename
            }
        } else if (pointInRect(g.marker, m.x, m.y)) {
            // Markers / flags will live here. Nothing yet; the click is used up.
        } else if (pointInRect(g.ruler, m.x, m.y) || pointInRect(g.loop, m.x, m.y)) {
            const float startX = g.ruler.x + static_cast<float>(s.loopStartBeat * beatPx) - scrollXc;
            const float endX   = g.ruler.x + static_cast<float>(s.loopEndBeat   * beatPx) - scrollXc;
            const bool inLoopStrip = pointInRect(g.loop, m.x, m.y);   // the loop edges are grabbed in their own strip
            if (inLoopStrip && s.hasLoop && std::fabs(m.x - startX) <= kLoopEdgePx && std::fabs(m.x - startX) <= std::fabs(m.x - endX)) {
                s.drag = Drag::LoopStart;
            } else if (inLoopStrip && s.hasLoop && std::fabs(m.x - endX) <= kLoopEdgePx) {
                s.drag = Drag::LoopEnd;
            } else if (m.ctrlHeld) {
                s.drag = Drag::Region;          // Ctrl+drag: select a range
                s.regionFromRuler = true;
            } else {
                s.drag = Drag::Ruler;           // plain: scrub the playhead
            }
        } else if (pointInRect(g.vbar, m.x, m.y)) {
            const Thumb t = thumbFor(g.vbar.y, g.vbar.h, s.scrollY, g.maxScrollY, g.lanes.h, g.totalH);
            const bool onHandle = m.y >= t.start && m.y <= t.start + t.len;
            s.grabOffset = onHandle ? m.y - t.start : t.len * 0.5f;
            s.drag = Drag::VScroll;
        } else if (g.busVbar.h > 0.0f && pointInRect(g.busVbar, m.x, m.y)) {
            const Thumb t = thumbFor(g.busVbar.y, g.busVbar.h, s.scrollYb, g.busMaxScrollY, g.busLanes.h, g.busTotalH);
            const bool onHandle = m.y >= t.start && m.y <= t.start + t.len;
            s.grabOffset = onHandle ? m.y - t.start : t.len * 0.5f;
            s.drag = Drag::VScrollBus;
        } else if (g.hasH && pointInRect(g.hbar, m.x, m.y)) {
            const Thumb t = thumbFor(g.hbar.x, g.hbar.w, s.scrollX, g.maxScrollX, g.lanes.w, g.totalW);
            const bool onHandle = m.x >= t.start && m.x <= t.start + t.len;
            s.grabOffset = onHandle ? m.x - t.start : t.len * 0.5f;
            s.drag = Drag::HScroll;
        } else if (autoEditable) {
            // Click in an automation lane: on a point takes it; a double-click elsewhere adds a point there and takes it.
            // A click on a lane that was not the selected one only selects it (its points were not drawn, so none is grabbed).
            const bool laneWasSelected = s.autoSelTrack == autoHit.track && s.autoSelLane == autoHit.lane;
            s.autoSelTrack = autoHit.track;
            s.autoSelLane = autoHit.lane;
            if (!isBusOwner(*mixer, static_cast<std::size_t>(autoHit.track))) { s.selTrack = autoHit.track; s.selClip = -1; }
            AutomationRig& tr = rigAt(*mixer, static_cast<std::size_t>(autoHit.track));
            std::vector<AutomationLane> before = tr.lanesCopy();
            std::vector<AutomationLane> work = before;
            AutomationLane& baseLane = work[static_cast<std::size_t>(autoHit.lane)];
            const bool inStrip = m.y < autoHit.row.y + kAutoStripH;
            const bool selectOnly = !laneWasSelected && !inStrip;
            // The curve under the mouse: the lane's own points, or the pattern of the item that plays there
            // (copied into patCurve, edited, and put back by storeCurve()).
            const AutoCtx cx = inStrip ? AutoCtx{} : autoCtxAt(baseLane, beatAtX(m.x));
            AutomationLane patCurve = cx.pattern != 0 ? autoPatternCurve(baseLane, cx.pattern) : AutomationLane{};
            AutomationLane& lane = cx.pattern != 0 ? patCurve : baseLane;
            const float ox = autoOriginX + static_cast<float>(cx.shift) * beatPx;
            const auto storeCurve = [&] { if (cx.pattern != 0) baseLane.setPatternPoints(cx.pattern, patCurve.points()); };
            int pi = (cx.blocked || selectOnly) ? -1 : autoPointAt(lane, autoHit.info, autoHit.row, ox, beatPx, m.x, m.y);
            bool added = false;
            // On a bend handle: a drag bends the segment, a double-click straightens it again.
            const int hi = pi < 0 && !cx.blocked && !selectOnly ? autoHandleAt(lane, autoHit.info, autoHit.row, ox, beatPx, m.x, m.y) : -1;
            const bool bend = hi >= 0 && !m.leftDoubleClicked;
            if (hi >= 0 && m.leftDoubleClicked) {
                lane.setTension(static_cast<std::size_t>(hi), 0.0f);
                storeCurve();
                commitAuto(tr, before, std::move(work), "Reset Curve");
            }
            if (bend) pi = hi;
            if (inStrip && m.leftDoubleClicked) {
                // Double-click on the strip: where no item is, a new item made from the curve that is there; on
                // an item that shares its pattern with another, a pattern of its own.
                const double beat = std::clamp(snapBeat(beatAtX(m.x)), 0.0, static_cast<double>(kBeats));
                const int under = lane.itemIndexAt(beatAtX(m.x));
                if (under < 0) {
                    if (lane.makeItemFromCurve(beat, kAutoItemBeats, autoHit.info.toggle ? AutomationShape::Hold : AutomationShape::Linear) >= 0) commitAuto(tr, before, std::move(work), "Add Automation Item");
                } else if (lane.patternUsers(lane.items()[static_cast<std::size_t>(under)].pattern) > 1 &&
                           lane.makeItemUnique(static_cast<std::size_t>(under))) {
                    commitAuto(tr, before, std::move(work), "Make Automation Item Unique");
                }
            }
            if (inStrip && !m.leftDoubleClicked) {
                // Press on the strip: the right edge of an item changes its length, the rest of it moves it
                // (with Ctrl: a linked copy moves, the item stays).
                const double hereBeat = beatAtX(m.x);
                int ii = -1;
                bool resize = false;
                for (std::size_t k = 0; k < lane.items().size(); ++k) {
                    if (std::fabs(autoOriginX + static_cast<float>(lane.itemEnd(k)) * beatPx - m.x) <= 5.0f) { ii = static_cast<int>(k); resize = true; break; }
                }
                if (ii < 0) ii = lane.itemIndexAt(hereBeat);
                bool copy = false;
                if (ii >= 0 && !resize && m.ctrlHeld) {
                    const AutomationItem src = lane.items()[static_cast<std::size_t>(ii)];
                    ii = lane.addItem(src.pattern, src.start, src.length);   // (nothing is kept unless it is moved)
                    copy = ii >= 0;
                }
                if (ii >= 0) {
                    s.drag = Drag::AutoItem;
                    s.autoTrack = autoHit.track;
                    s.autoLane = autoHit.lane;
                    s.autoPoint = ii;
                    s.autoItemResize = resize;
                    s.autoItemLoop = resize && m.shiftHeld;   // Shift on the edge: where the pattern starts over
                    s.autoItemCopy = copy;
                    s.autoItemGrab = hereBeat - lane.items()[static_cast<std::size_t>(ii)].start;
                    s.autoChanged = false;
                    s.autoMoved = false;
                    s.autoTension = false;
                    s.autoPressX = m.x;
                    s.autoPressY = m.y;
                    s.autoBefore = std::move(before);
                    s.autoWork = std::move(work);
                }
            }
            if (!inStrip && !cx.blocked && !selectOnly && pi < 0 && hi < 0 && m.leftDoubleClicked) {
                const double beat = std::clamp(snapBeat(beatAtX(m.x)) - cx.shift, 0.0, cx.pattern != 0 ? cx.length : static_cast<double>(kBeats));
                lane.addOrSetPoint(beat, autoValueAtY(autoPlot(autoHit.row), autoHit.info, m.y),
                                   autoHit.info.toggle ? AutomationShape::Hold : AutomationShape::Linear);
                for (std::size_t i = 0; i < lane.points().size(); ++i) {
                    if (lane.points()[i].beat == beat) pi = static_cast<int>(i);
                }
                added = pi >= 0;
            }
            if (pi >= 0) {
                storeCurve();
                s.autoPattern = cx.pattern;
                s.autoShift = cx.shift;
                s.autoPatLen = cx.length;
                s.drag = Drag::AutoPoint;
                s.autoTrack = autoHit.track;
                s.autoLane = autoHit.lane;
                s.autoPoint = pi;
                s.autoChanged = added;
                s.autoTension = bend;
                s.autoMoved = added;   // a new point sits under the mouse already
                s.autoPressX = m.x;
                s.autoPressY = m.y;
                s.autoBefore = std::move(before);
                s.autoWork = work;
                if (added) tr.publish(std::move(work));
            }
        } else if (editTracks > 0 && pointInRect(g.lanes, m.x, m.y)) {
            // Click in the lanes: select the clip under the mouse and start moving / trimming it.
            s.autoSelTrack = s.autoSelLane = -1;   // (no automation lane shows its points then)
            s.selTrack = -1;
            s.selClip = -1;
            s.dragBefore.clear();
            s.midiBefore.clear();
            s.midiLists.clear();
            const int ti = laneAt(mixer, editTracks, m.y - g.lanes.y + scrollYc);
            if (ti >= 0 &&
                !isTrackRemoved(mixer, static_cast<std::size_t>(ti))) {
                s.selTrack = ti;
                const float laneTop = g.lanes.y - scrollYc + laneOffset(mixer, static_cast<std::size_t>(ti));
                const auto& clips = mixer->trackAt(static_cast<std::size_t>(ti)).track->clips();
                if (mixer->trackAt(static_cast<std::size_t>(ti)).isMidi()) {
                    // A MIDI track: the clips are in beats.
                    if (m.y >= laneTop + kClipInsetY && m.y <= laneTop + laneHeight(mixer, static_cast<std::size_t>(ti)) - kClipInsetY) {
                        const auto& insts = mixer->trackAt(static_cast<std::size_t>(ti)).midi->instances();
                        for (int ci = static_cast<int>(insts.size()) - 1; ci >= 0; --ci) {   // top-most first
                            const MidiClipInstance& c = insts[static_cast<std::size_t>(ci)];
                            const float x1 = g.lanes.x - scrollXc + static_cast<float>(c.startBeat) * beatPx;
                            const float x2 = g.lanes.x - scrollXc + static_cast<float>(c.endBeat()) * beatPx;
                            if (m.x < x1 || m.x > x2) continue;

                            s.selClip = ci;
                            Drag zone = Drag::ClipMove;
                            if (x2 - x1 >= kMinTrimClipPx) {
                                if (m.x - x1 < trimEdgePx(x2 - x1)) zone = Drag::ClipTrimStart;
                                else if (x2 - m.x < trimEdgePx(x2 - x1)) zone = Drag::ClipTrimEnd;
                            }
                            s.drag = zone;
                            s.midiBefore = insts;
                            s.dragSrcTrack = ti;
                            s.dragSrcClip = ci;
                            s.dragCurTrack = ti;
                            s.dragLists.clear();
                            s.midiLists.clear();
                            if (zone == Drag::ClipMove) {   // every MIDI track's list, for moving across tracks
                                for (std::size_t k = 0; k < editTracks; ++k) {
                                    s.midiLists.push_back(isTrackRemoved(mixer, k) || !mixer->trackAt(k).isMidi()
                                                              ? std::vector<MidiClipInstance>{}
                                                              : mixer->trackAt(k).midi->instances());
                                }
                            }
                            s.grabBeats = beatAtX(m.x) - c.startBeat;
                            s.dragChanged = false;
                            if (m.leftDoubleClicked) {   // open this clip in the piano roll
                                s.openRollTrack = ti;
                                s.openRollClip = ci;
                            }
                            break;
                        }
                    }

                    // Double-click on an empty part of a MIDI lane: a new empty clip (one bar, or
                    // as much as fits before the next clip), opened in the piano roll.
                    if (s.selClip < 0 && m.leftDoubleClicked && patterns != nullptr && undo != nullptr) {
                        MidiTrack& mt = *mixer->trackAt(static_cast<std::size_t>(ti)).midi;
                        const std::vector<MidiClipInstance> before = mt.instances();
                        const double mouseBeat = beatAtX(m.x);
                        double lo = 0.0;
                        double hi = static_cast<double>(kBeats);
                        bool onClip = false;
                        for (const MidiClipInstance& c : before) {
                            if (mouseBeat >= c.startBeat && mouseBeat < c.endBeat()) onClip = true;
                            else if (c.endBeat() <= mouseBeat) lo = std::max(lo, c.endBeat());
                            else hi = std::min(hi, c.startBeat);
                        }
                        const double start = std::max(lo, std::floor(mouseBeat));
                        const double len = std::min(std::max(1.0, transport.beatsPerBar()), hi - start);
                        if (!onClip && len >= kMinClipBeats) {
                            const std::uint32_t id = patterns->add("Pattern " + std::to_string(patterns->count() + 1));
                            if (id != kNoPattern) {   // (the store can be full)
                                patterns->publish(id);
                                std::vector<MidiClipInstance> after = before;
                                after.push_back(MidiClipInstance{id, start, len, 0.0});
                                undo->execute(std::make_unique<SetMidiInstancesCommand>(
                                    mt, before, std::move(after), "New MIDI Clip"));
                                s.selClip = static_cast<int>(before.size());
                                s.openRollTrack = ti;
                                s.openRollClip = s.selClip;
                            }
                        }
                    }
                } else if (m.y >= laneTop + kClipInsetY && m.y <= laneTop + laneHeight(mixer, static_cast<std::size_t>(ti)) - kClipInsetY) {
                    for (int ci = static_cast<int>(clips.size()) - 1; ci >= 0; --ci) {   // top-most first
                        const AudioClip& c = clips[static_cast<std::size_t>(ci)];
                        const float x1 = g.lanes.x - scrollXc + static_cast<float>(
                            static_cast<double>(c.timelineStartFrame) / framesPerBeat) * beatPx;
                        const float x2 = g.lanes.x - scrollXc + static_cast<float>(
                            static_cast<double>(c.timelineEndFrame()) / framesPerBeat) * beatPx;
                        if (m.x < x1 || m.x > x2) continue;

                        s.selClip = ci;
                        Drag zone = Drag::ClipMove;
                        double refFrame = 0.0;
                        const float areaTop = laneTop + kClipInsetY + kClipHeaderH;
                        const bool folded = mixer->trackAt(static_cast<std::size_t>(ti)).collapsed;   // no fade handles
                        const float inPx = static_cast<float>(static_cast<double>(c.fadeInFrames) / framesPerBeat) * beatPx;
                        const float outPx = static_cast<float>(static_cast<double>(c.fadeOutFrames) / framesPerBeat) * beatPx;
                        if (!folded && x2 - x1 >= kMinFadeClipPx && pointInRectPad(fadeInHandle(x1, areaTop, inPx), m.x, m.y, 2.0f)) {
                            zone = Drag::FadeIn;
                            refFrame = static_cast<double>(c.timelineStartFrame + c.fadeInFrames);
                        } else if (!folded && x2 - x1 >= kMinFadeClipPx && pointInRectPad(fadeOutHandle(x2, areaTop, outPx), m.x, m.y, 2.0f)) {
                            zone = Drag::FadeOut;
                            refFrame = static_cast<double>(c.timelineEndFrame() - c.fadeOutFrames);
                        } else if (x2 - x1 >= kMinTrimClipPx) {
                            if (m.x - x1 < trimEdgePx(x2 - x1)) zone = Drag::ClipTrimStart;
                            else if (x2 - m.x < trimEdgePx(x2 - x1)) zone = Drag::ClipTrimEnd;
                        }
                        s.drag = zone;
                        s.dragBefore = clips;
                        s.dragSrcTrack = ti;
                        s.dragSrcClip = ci;
                        s.dragCurTrack = ti;
                        s.dragLists.clear();
                        if (zone == Drag::ClipMove) {
                            for (std::size_t k = 0; k < editTracks; ++k) {
                                s.dragLists.push_back(
                                    isTrackRemoved(mixer, k) ? std::vector<AudioClip>{} : mixer->trackAt(k).track->clips()
                                );
                            }
                        }
                        s.grabFrames = (zone == Drag::FadeIn || zone == Drag::FadeOut)
                            ? frameAtX(m.x) - refFrame
                            : frameAtX(m.x) - static_cast<double>(c.timelineStartFrame);
                        s.dragChanged = false;
                        break;
                    }
                }
            }
        }
    }

    // A press on empty lane space (no clip, not a double-click) starts a region drag too.
    if (m.leftPressed && s.drag == Drag::None && s.selClip < 0 && !m.leftDoubleClicked &&
        pointInRect(g.lanes, m.x, m.y)) {
        s.drag = Drag::Region;
        s.regionFromRuler = false;
    }
    if (m.leftPressed && s.drag == Drag::Region) {
        s.regionAnchor = std::clamp(snapBeat(beatAtX(m.x)), 0.0, static_cast<double>(kBeats));
        s.regionPressX = m.x;
        s.regionMoved = false;
    }

    // Clip drags edit the live clip lists every frame; release records the undo step from dragBefore / midiBefore.
    // Do what the drag says. (leftPressed is also checked, so a very quick click still counts.)
    const bool held = m.leftDown || m.leftPressed;
    if (held) {
        if (s.drag == Drag::Ruler) {
            const float beat = (m.x - g.ruler.x + s.scrollX) / beatPx;
            const double clamped = std::clamp(static_cast<double>(beat), 0.0, static_cast<double>(kBeats) - 0.01);
            transport.seek(transport.beatsToFrames(clamped, static_cast<double>(sampleRate)));
        } else if (s.drag == Drag::Region) {
            if (std::fabs(m.x - s.regionPressX) >= kRegionDragPx) s.regionMoved = true;
            if (s.regionMoved) {
                const double b = std::clamp(snapBeat(beatAtX(m.x)), 0.0, static_cast<double>(kBeats));
                double lo = std::min(s.regionAnchor, b);
                double hi = std::max(s.regionAnchor, b);
                if (hi - lo < minRegion) {
                    if (b >= s.regionAnchor) hi = std::min(lo + minRegion, static_cast<double>(kBeats)), lo = hi - minRegion;
                    else lo = std::max(hi - minRegion, 0.0), hi = lo + minRegion;
                }
                s.hasSel = true;
                s.selStartBeat = lo;
                s.selEndBeat = hi;
            }
        } else if (s.drag == Drag::LoopStart) {
            s.loopStartBeat = std::clamp(snapBeat(beatAtX(m.x)), 0.0, s.loopEndBeat - minRegion);
        } else if (s.drag == Drag::LoopEnd) {
            s.loopEndBeat = std::clamp(snapBeat(beatAtX(m.x)), s.loopStartBeat + minRegion, static_cast<double>(kBeats));
        } else if (isClipDrag(s.drag) && s.dragSrcTrack >= 0 && s.dragSrcClip >= 0 && mixer != nullptr &&
                   static_cast<std::size_t>(s.dragSrcClip) < s.midiBefore.size() &&
                   static_cast<std::size_t>(s.dragSrcTrack) < editTracks &&
                   !isTrackRemoved(mixer, static_cast<std::size_t>(s.dragSrcTrack)) &&
                   mixer->trackAt(static_cast<std::size_t>(s.dragSrcTrack)).isMidi()) {
            // Moving / trimming a MIDI clip, in beats. A move can go to another MIDI track.
            MidiTrack& midiTrack = *mixer->trackAt(static_cast<std::size_t>(s.dragSrcTrack)).midi;
            const std::size_t srcClip = static_cast<std::size_t>(s.dragSrcClip);
            const MidiClipInstance& orig = s.midiBefore[srcClip];
            const double mouseBeat = beatAtX(m.x);
            const double lastBeat = static_cast<double>(kBeats);

            MidiClipInstance c = orig;
            bool acrossDone = false;   // a move to another track is applied in full inside the branch below
            if (s.drag == Drag::ClipMove) {
                c.startBeat = std::clamp(snapBeat(mouseBeat - s.grabBeats), 0.0,
                                         std::max(0.0, lastBeat - orig.lengthBeats));

                // The MIDI track under the mouse (above the first / below the last lane = the nearest
                // track); over an audio track it stays where it was.
                const std::size_t src = static_cast<std::size_t>(s.dragSrcTrack);
                const int row = laneNearest(mixer, editTracks, m.y - g.lanes.y + scrollYc);
                std::size_t dst = static_cast<std::size_t>(std::max(row, 0));
                if (dst >= editTracks || dst >= s.midiLists.size() || isTrackRemoved(mixer, dst) ||
                    !mixer->trackAt(dst).isMidi()) {
                    dst = static_cast<std::size_t>(s.dragCurTrack);
                }
                // Left a track it was only passing over: put that track back as it was.
                if (static_cast<int>(dst) != s.dragCurTrack && s.dragCurTrack != s.dragSrcTrack) {
                    const std::size_t prev = static_cast<std::size_t>(s.dragCurTrack);
                    if (prev < s.midiLists.size() && !isTrackRemoved(mixer, prev) && mixer->trackAt(prev).isMidi())
                        mixer->trackAt(prev).midi->setInstances(s.midiLists[prev]);
                }
                s.dragCurTrack = static_cast<int>(dst);

                if (dst != src) {
                    std::vector<MidiClipInstance> srcWork = s.midiBefore;
                    srcWork.erase(srcWork.begin() + static_cast<std::ptrdiff_t>(srcClip));
                    std::vector<MidiClipInstance> dstWork = s.midiLists[dst];
                    dstWork.push_back(c);
                    s.selTrack = static_cast<int>(dst);
                    s.selClip = static_cast<int>(dstWork.size()) - 1;
                    midiTrack.setInstances(std::move(srcWork));
                    mixer->trackAt(dst).midi->setInstances(std::move(dstWork));
                    s.dragChanged = true;
                    acrossDone = true;
                }
            } else if (s.drag == Drag::ClipTrimEnd) {
                const double end = std::clamp(snapBeat(mouseBeat), orig.startBeat + kMinClipBeats,
                                              std::max(orig.startBeat + kMinClipBeats, lastBeat));
                c.lengthBeats = end - orig.startBeat;
            } else {   // trim start: the pattern keeps its place, so the offset moves with the start
                const double earliest = std::max(0.0, orig.startBeat - orig.offsetBeats);
                const double latest = std::max(earliest, orig.endBeat() - kMinClipBeats);
                const double start = std::clamp(snapBeat(mouseBeat), earliest, latest);
                const double delta = start - orig.startBeat;
                c.startBeat = start;
                c.offsetBeats = orig.offsetBeats + delta;
                c.lengthBeats = orig.lengthBeats - delta;
            }

            if (!acrossDone) {
                const bool changed = c.startBeat != orig.startBeat || c.lengthBeats != orig.lengthBeats ||
                                     c.offsetBeats != orig.offsetBeats;
                if (changed || s.dragChanged) {
                    std::vector<MidiClipInstance> work = s.midiBefore;
                    work[srcClip] = c;
                    midiTrack.setInstances(std::move(work));
                    s.selTrack = s.dragSrcTrack;
                    s.selClip = s.dragSrcClip;
                    s.dragChanged = true;
                }
            }

        } else if (isClipDrag(s.drag) && s.dragSrcTrack >= 0 && s.dragSrcClip >= 0 &&
                   static_cast<std::size_t>(s.dragSrcClip) < s.dragBefore.size() && mixer != nullptr &&
                   static_cast<std::size_t>(s.dragSrcTrack) < editTracks &&
                   !isTrackRemoved(mixer, static_cast<std::size_t>(s.dragSrcTrack))) {
            const std::size_t src = static_cast<std::size_t>(s.dragSrcTrack);
            const std::size_t srcClip = static_cast<std::size_t>(s.dragSrcClip);
            const AudioClip& orig = s.dragBefore[srcClip];
            const double mouseFrame = frameAtX(m.x);

            if (s.drag == Drag::ClipMove) {
                std::size_t start = snapFrame(mouseFrame - s.grabFrames);
                if (start + orig.lengthFrames > maxFrame) start = maxFrame > orig.lengthFrames ? maxFrame - orig.lengthFrames : 0;

                // Track under the mouse (above the first or below the last lane = nearest track).
                const int row = laneNearest(mixer, editTracks, m.y - g.lanes.y + scrollYc);
                std::size_t dst = static_cast<std::size_t>(std::max(row, 0));
                if (mixer->trackAt(dst).isMidi() || isTrackRemoved(mixer, dst))
                    dst = static_cast<std::size_t>(s.dragCurTrack);

                // Left a track it was only passing over: put that track back as it was.
                if (static_cast<int>(dst) != s.dragCurTrack && s.dragCurTrack != s.dragSrcTrack) {
                    const std::size_t prev = static_cast<std::size_t>(s.dragCurTrack);
                    if (prev < s.dragLists.size() && !isTrackRemoved(mixer, prev))
                        mixer->trackAt(prev).track->setClips(s.dragLists[prev]);
                }
                s.dragCurTrack = static_cast<int>(dst);

                AudioClip moved = orig;
                moved.timelineStartFrame = start;
                if (dst == src) {
                    std::vector<AudioClip> work = s.dragBefore;
                    work[srcClip] = moved;
                    mixer->trackAt(src).track->setClips(std::move(work));
                    s.selTrack = s.dragSrcTrack;
                    s.selClip = s.dragSrcClip;
                } else if (dst < s.dragLists.size() && !isTrackRemoved(mixer, dst)) {
                    std::vector<AudioClip> srcWork = s.dragBefore;
                    srcWork.erase(srcWork.begin() + s.dragSrcClip);
                    std::vector<AudioClip> dstWork = s.dragLists[dst];
                    dstWork.push_back(moved);
                    s.selTrack = static_cast<int>(dst);
                    s.selClip = static_cast<int>(dstWork.size()) - 1;
                    mixer->trackAt(src).track->setClips(std::move(srcWork));
                    mixer->trackAt(dst).track->setClips(std::move(dstWork));
                }
                if (dst != src || start != orig.timelineStartFrame || s.dragChanged) s.dragChanged = true;
            } else {
                AudioClip t = orig;
                if (s.drag == Drag::FadeIn || s.drag == Drag::FadeOut) {
                    const double ref = mouseFrame - s.grabFrames;
                    if (s.drag == Drag::FadeIn) {
                        const std::size_t len = snapFrame(std::max(0.0, ref - static_cast<double>(orig.timelineStartFrame)));
                        t.fadeInFrames = std::min(len, orig.lengthFrames - std::min(orig.fadeOutFrames, orig.lengthFrames));
                    } else {
                        const std::size_t len = snapFrame(std::max(0.0, static_cast<double>(orig.timelineEndFrame()) - ref));
                        t.fadeOutFrames = std::min(len, orig.lengthFrames - std::min(orig.fadeInFrames, orig.lengthFrames));
                    }
                } else if (s.drag == Drag::ClipTrimStart) {
                    if (!t.trimStartTo(snapFrame(mouseFrame))) t = orig;
                } else {
                    if (!t.trimEndTo(std::min(snapFrame(mouseFrame), maxFrame))) t = orig;
                }
                const bool changed = t.timelineStartFrame != orig.timelineStartFrame ||
                                     t.lengthFrames != orig.lengthFrames ||
                                     t.sourceOffsetFrame != orig.sourceOffsetFrame ||
                                     t.fadeInFrames != orig.fadeInFrames ||
                                     t.fadeOutFrames != orig.fadeOutFrames;
                if (changed || s.dragChanged) {
                    std::vector<AudioClip> work = s.dragBefore;
                    work[srcClip] = t;
                    mixer->trackAt(src).track->setClips(std::move(work));
                    s.dragChanged = true;
                }
            }
        } else if (s.drag == Drag::VScroll && g.maxScrollY > 0.0f) {
            const Thumb t = thumbFor(g.vbar.y, g.vbar.h, s.scrollY, g.maxScrollY, g.lanes.h, g.totalH);
            const float range = g.vbar.h - t.len;
            if (range > 0.0f) {
                s.scrollY = std::clamp((m.y - g.vbar.y - s.grabOffset) / range * g.maxScrollY, 0.0f, g.maxScrollY);
                s.targetScrollY = s.scrollY;
            }
        } else if (s.drag == Drag::PaneSplit) {
            // the middle of the gap follows the mouse: the bus pane is what is left below it
            const float room = g.busLanes.y + g.busLanes.h - g.outer.y - TimelineWidget::kPaneGap;
            if (room > 1.0f) {
                const float frac = (g.busLanes.y + g.busLanes.h - m.y - TimelineWidget::kPaneGap * 0.5f) / room;
                s.busPaneFrac = std::clamp(frac, TimelineWidget::kMinPaneFrac, 1.0f - TimelineWidget::kMinPaneFrac);
            }
        } else if (s.drag == Drag::VScrollBus && g.busMaxScrollY > 0.0f) {
            const Thumb t = thumbFor(g.busVbar.y, g.busVbar.h, s.scrollYb, g.busMaxScrollY, g.busLanes.h, g.busTotalH);
            const float range = g.busVbar.h - t.len;
            if (range > 0.0f) {
                s.scrollYb = std::clamp((m.y - g.busVbar.y - s.grabOffset) / range * g.busMaxScrollY, 0.0f, g.busMaxScrollY);
                s.targetScrollYb = s.scrollYb;
            }
        } else if (s.drag == Drag::HScroll && g.maxScrollX > 0.0f) {
            const Thumb t = thumbFor(g.hbar.x, g.hbar.w, s.scrollX, g.maxScrollX, g.lanes.w, g.totalW);
            const float range = g.hbar.w - t.len;
            if (range > 0.0f) {
                s.scrollX = std::clamp((m.x - g.hbar.x - s.grabOffset) / range * g.maxScrollX, 0.0f, g.maxScrollX);
                s.targetScrollX = s.scrollX;
            }
        }
    }

    // Mouse released after moving / trimming a clip: record it for undo (the lists are already live).
    if (!m.leftDown && isClipDrag(s.drag)) {
        if (!s.midiBefore.empty()) {
            if (s.dragChanged && mixer != nullptr && s.dragSrcTrack >= 0 &&
                static_cast<std::size_t>(s.dragSrcTrack) < editTracks &&
                !isTrackRemoved(mixer, static_cast<std::size_t>(s.dragSrcTrack)) && undo != nullptr) {
                MidiTrack& mt = *mixer->trackAt(static_cast<std::size_t>(s.dragSrcTrack)).midi;
                if (s.dragCurTrack != s.dragSrcTrack && s.dragCurTrack >= 0 &&
                    static_cast<std::size_t>(s.dragCurTrack) < s.midiLists.size() &&
                    !isTrackRemoved(mixer, static_cast<std::size_t>(s.dragCurTrack)) &&
                    mixer->trackAt(static_cast<std::size_t>(s.dragCurTrack)).isMidi()) {
                    MidiTrack& dstMt = *mixer->trackAt(static_cast<std::size_t>(s.dragCurTrack)).midi;
                    std::vector<SetMidiTracksInstancesCommand::Entry> entries;
                    entries.push_back({&mt, std::move(s.midiBefore), mt.instances()});
                    entries.push_back({&dstMt, s.midiLists[static_cast<std::size_t>(s.dragCurTrack)], dstMt.instances()});
                    undo->execute(std::make_unique<SetMidiTracksInstancesCommand>(std::move(entries), "Move MIDI Clip To Track"));
                } else {
                const char* label = s.drag == Drag::ClipMove ? "Move MIDI Clip" : "Trim MIDI Clip";
                undo->execute(std::make_unique<SetMidiInstancesCommand>(mt, std::move(s.midiBefore), mt.instances(), label));
                }
            }
        } else if (s.dragChanged && mixer != nullptr && s.dragSrcTrack >= 0 &&
            static_cast<std::size_t>(s.dragSrcTrack) < editTracks &&
            !isTrackRemoved(mixer, static_cast<std::size_t>(s.dragSrcTrack)) && undo != nullptr) {
            AudioTrack& srcTr = *mixer->trackAt(static_cast<std::size_t>(s.dragSrcTrack)).track;
            if (s.dragCurTrack != s.dragSrcTrack && s.dragCurTrack >= 0 &&
                static_cast<std::size_t>(s.dragCurTrack) < s.dragLists.size() &&
                !isTrackRemoved(mixer, static_cast<std::size_t>(s.dragCurTrack))) {
                AudioTrack& dstTr = *mixer->trackAt(static_cast<std::size_t>(s.dragCurTrack)).track;
                std::vector<SetTracksClipsCommand::Entry> entries;
                entries.push_back({&srcTr, std::move(s.dragBefore), srcTr.clips()});
                entries.push_back({&dstTr, s.dragLists[static_cast<std::size_t>(s.dragCurTrack)], dstTr.clips()});
                undo->execute(std::make_unique<SetTracksClipsCommand>(std::move(entries), "Move Clip To Track"));
            } else {
                const char* label = s.drag == Drag::ClipMove ? "Move Clip"
                    : (s.drag == Drag::FadeIn || s.drag == Drag::FadeOut) ? "Fade Clip" : "Trim Clip";
                undo->execute(std::make_unique<SetTrackClipsCommand>(srcTr, std::move(s.dragBefore), srcTr.clips(), label));
            }
        }
        s.dragBefore.clear();
        s.midiBefore.clear();
        s.dragLists.clear();
        s.midiLists.clear();
        s.dragChanged = false;
    }
    // A press-and-release without moving: in the ruler it moves the playhead, in the lanes it
    // clears the selected range.
    if (!m.leftDown && s.drag == Drag::Region && !s.regionMoved) {
        if (s.regionFromRuler) {
            const double clamped = std::clamp(beatAtX(s.regionPressX), 0.0, static_cast<double>(kBeats) - 0.01);
            transport.seek(transport.beatsToFrames(clamped, sr));
        } else {
            s.hasSel = false;
        }
    }
    // Dragging a lane's bottom edge: the new height follows the mouse (a view setting: no undo, like folding).
    if (s.drag == Drag::LaneResize) {
        const std::size_t rt = static_cast<std::size_t>(std::max(s.resizeTrack, 0));
        if (!m.leftDown || mixer == nullptr || s.resizeTrack < 0 || rt >= mixer->trackCount() ||
            mixer->trackAt(rt).isRemoved() || mixer->trackAt(rt).collapsed) {
            s.drag = Drag::None;
            s.resizeTrack = -1;
        } else {
            mixer->trackAt(rt).laneHeight = std::clamp(s.resizeStartH + (m.y - s.resizeStartY),
                                                       TimelineWidget::kMinLaneH, TimelineWidget::kMaxLaneH);
        }
    }
    // Dragging an automation point: the point follows the mouse (beat snapped, between its neighbours; value inside the
    // knob's range) and the lanes are published as it goes, so the sound follows. One undo step at the release.
    if (s.drag == Drag::AutoItem) {
        const std::size_t at = static_cast<std::size_t>(std::max(s.autoTrack, 0));
        const std::size_t al = static_cast<std::size_t>(std::max(s.autoLane, 0));
        const bool ok = m.leftDown && mixer != nullptr && s.autoTrack >= 0 && !ownerGone(*mixer, at) && al < s.autoWork.size() &&
                        s.autoPoint >= 0 && static_cast<std::size_t>(s.autoPoint) < s.autoWork[al].items().size();
        if (ok) {
            if (std::fabs(m.x - s.autoPressX) >= 2.0f) s.autoMoved = true;
            if (s.autoMoved) {
                AutomationLane& lane = s.autoWork[al];
                const std::size_t ii = static_cast<std::size_t>(s.autoPoint);
                const AutomationItem cur = lane.items()[ii];
                const double minLen = std::max(snapStep, 0.0625);
                if (s.autoItemResize && s.autoItemLoop) {
                    // Shift on the edge: where the pattern starts over (every item that shares it follows).
                    const AutomationPattern* pat = lane.findPattern(cur.pattern);
                    const double len = std::max(snapBeat(beatAtX(m.x)) - cur.start, minLen);
                    if (pat != nullptr && len != pat->length && lane.setPatternLength(cur.pattern, len)) {
                        s.autoChanged = true;
                        rigAt(*mixer, at).publish(s.autoWork);
                    }
                } else if (s.autoItemResize) {
                    double len = std::max(snapBeat(beatAtX(m.x)) - cur.start, minLen);
                    if (ii + 1 < lane.items().size()) len = std::min(len, std::max(lane.items()[ii + 1].start - cur.start, minLen));   // (not under the next item)
                    if (len != cur.length && lane.setItemLength(ii, len)) {
                        s.autoChanged = true;
                        rigAt(*mixer, at).publish(s.autoWork);
                    }
                } else {
                    const double start = std::max(0.0, snapBeat(beatAtX(m.x) - s.autoItemGrab));
                    if (start != cur.start || s.autoItemCopy) {
                        const int ni = lane.moveItem(ii, start);
                        if (ni >= 0) s.autoPoint = ni;
                        if (start != cur.start) {
                            s.autoChanged = true;
                            rigAt(*mixer, at).publish(s.autoWork);
                        }
                    }
                }
            }
        } else {
            if (s.autoChanged && mixer != nullptr && !ownerGone(*mixer, at)) {
                commitAuto(rigAt(*mixer, at), std::move(s.autoBefore), std::move(s.autoWork),
                           s.autoItemCopy ? "Copy Automation Item"
                           : s.autoItemLoop ? "Change Pattern Length" : s.autoItemResize ? "Resize Automation Item" : "Move Automation Item");
            }
            s.drag = Drag::None;
            s.autoTrack = s.autoLane = s.autoPoint = -1;
            s.autoChanged = s.autoMoved = s.autoTension = s.autoItemResize = s.autoItemCopy = s.autoItemLoop = false;
            s.autoBefore.clear();
            s.autoWork.clear();
        }
    }
    if (s.drag == Drag::AutoPoint) {
        s.autoReadShown = false;   // (set again below while a point is being moved)
        const std::size_t at = static_cast<std::size_t>(std::max(s.autoTrack, 0));
        const std::size_t al = static_cast<std::size_t>(std::max(s.autoLane, 0));
        const bool ok = m.leftDown && mixer != nullptr && s.autoTrack >= 0 && !ownerGone(*mixer, at) && al < s.autoWork.size() &&
                        s.autoPoint >= 0 &&
                        static_cast<std::size_t>(s.autoPoint) < (s.autoPattern != 0 ? (s.autoWork[al].findPattern(s.autoPattern) != nullptr
                                                                                       ? s.autoWork[al].findPattern(s.autoPattern)->points.size() : 0)
                                                                                    : s.autoWork[al].size());
        if (ok) {
            AutomationRig& tr = rigAt(*mixer, at);
            if (std::fabs(m.x - s.autoPressX) >= 2.0f || std::fabs(m.y - s.autoPressY) >= 2.0f) s.autoMoved = true;
            if (s.autoMoved && s.autoTension) {
                // Bending: the segment's middle follows the mouse (up or down), as a tension from -1 to 1.
                AutomationLane& baseLane = s.autoWork[al];
                AutomationLane patCurve = s.autoPattern != 0 ? autoPatternCurve(baseLane, s.autoPattern) : AutomationLane{};
                AutomationLane& lane = s.autoPattern != 0 ? patCurve : baseLane;
                const AutomationTargetInfo info = infoAt(*mixer, at, baseLane.target());
                const float rowTop = ownerTop(at) + laneHeight(mixer, at) + static_cast<float>(al) * kAutoRowH;
                const RectPx plot = autoPlot(RectPx{autoOriginX, rowTop, g.totalW, kAutoRowH});
                const std::size_t pn = static_cast<std::size_t>(s.autoPoint);
                if (pn + 1 < lane.points().size() && lane.points()[pn].value != lane.points()[pn + 1].value) {
                    const float a = lane.points()[pn].value;
                    const float b = lane.points()[pn + 1].value;
                    const float tension = autoTensionForMiddle((autoValueAtY(plot, info, m.y) - a) / (b - a));
                    if (tension != lane.points()[pn].tension) {
                        lane.setTension(pn, tension);
                        if (s.autoPattern != 0) baseLane.setPatternPoints(s.autoPattern, patCurve.points());
                        s.autoChanged = true;
                        tr.publish(s.autoWork);
                    }
                }
            } else if (s.autoMoved) {
                AutomationLane& baseLane = s.autoWork[al];
                AutomationLane patCurve = s.autoPattern != 0 ? autoPatternCurve(baseLane, s.autoPattern) : AutomationLane{};
                AutomationLane& lane = s.autoPattern != 0 ? patCurve : baseLane;
                const AutomationTargetInfo info = infoAt(*mixer, at, baseLane.target());
                const float rowTop = ownerTop(at) + laneHeight(mixer, at) + static_cast<float>(al) * kAutoRowH;
                const RectPx plot = autoPlot(RectPx{autoOriginX, rowTop, g.totalW, kAutoRowH});
                const std::size_t pn = static_cast<std::size_t>(s.autoPoint);
                const AutomationPoint old = lane.points()[pn];
                const double beat = std::clamp(snapBeat(beatAtX(m.x)) - s.autoShift, 0.0,
                                               s.autoPattern != 0 ? s.autoPatLen : static_cast<double>(kBeats));
                const float value = autoValueAtY(plot, info, m.y);
                lane.movePoint(pn, beat, value);
                const AutomationPoint now = lane.points()[pn];
                autoValueText(baseLane.target(), now.value, s.autoReadText, sizeof s.autoReadText);
                s.autoReadShown = true;
                s.autoReadX = m.x;
                s.autoReadY = m.y;
                if (now.beat != old.beat || now.value != old.value) {
                    if (s.autoPattern != 0) baseLane.setPatternPoints(s.autoPattern, patCurve.points());
                    s.autoChanged = true;
                    tr.publish(s.autoWork);
                }
            }
        } else {
            if (s.autoChanged && mixer != nullptr && !ownerGone(*mixer, at)) {
                commitAuto(rigAt(*mixer, at), std::move(s.autoBefore), std::move(s.autoWork),
                           s.autoTension ? "Bend Automation Curve" : "Move Automation Point");
            }
            s.drag = Drag::None;
            s.autoTrack = s.autoLane = s.autoPoint = -1;
            s.autoChanged = s.autoMoved = s.autoTension = false;
            s.autoPattern = 0;
            s.autoBefore.clear();
            s.autoWork.clear();
        }
    }
    if (!m.leftDown) s.drag = Drag::None;

    // The up-down cursor: while dragging a lane edge, or over one.
    s.laneResizeCursor = s.drag == Drag::LaneResize || s.drag == Drag::PaneSplit ||
                         (s.drag == Drag::None && g.busLanes.h > 0.0f && pointInRect(splitterZone(g), m.x, m.y));
    if (!s.laneResizeCursor && mixer != nullptr && s.drag == Drag::None && pointInRect(g.heads, m.x, m.y)) {
        const std::size_t n = std::min(trackCount, mixer->trackCount());
        for (std::size_t i = 0; i < n && !s.laneResizeCursor; ++i) {
            const MixerTrack& tr = mixer->trackAt(i);
            const float top = g.heads.y + laneOffset(mixer, i) - std::clamp(s.scrollY, 0.0f, g.maxScrollY);
            s.laneResizeCursor = !tr.isRemoved() && !tr.collapsed &&
                                 std::fabs(m.y - (top + laneHeight(mixer, i))) <= TimelineWidget::kLaneGrabPx;
        }
    }

    // Which audio clip is under the mouse (the fade handles show on it).
    if (s.drag == Drag::None) {
        s.hoverTrack = -1;
        s.hoverClip = -1;
        if (editTracks > 0 && pointInRect(g.lanes, m.x, m.y)) {
            const int ti = laneAt(mixer, editTracks, m.y - g.lanes.y + scrollYc);
            if (ti >= 0 &&
                !isTrackRemoved(mixer, static_cast<std::size_t>(ti)) &&
                !mixer->trackAt(static_cast<std::size_t>(ti)).isMidi()) {
                const float laneTop = g.lanes.y - scrollYc + laneOffset(mixer, static_cast<std::size_t>(ti));
                if (m.y >= laneTop + kClipInsetY && m.y <= laneTop + laneHeight(mixer, static_cast<std::size_t>(ti)) - kClipInsetY) {
                    const auto& clips = mixer->trackAt(static_cast<std::size_t>(ti)).track->clips();
                    for (int ci = static_cast<int>(clips.size()) - 1; ci >= 0; --ci) {
                        const AudioClip& c = clips[static_cast<std::size_t>(ci)];
                        const float x1 = g.lanes.x - scrollXc + static_cast<float>(
                            static_cast<double>(c.timelineStartFrame) / framesPerBeat) * beatPx;
                        const float x2 = g.lanes.x - scrollXc + static_cast<float>(
                            static_cast<double>(c.timelineEndFrame()) / framesPerBeat) * beatPx;
                        if (m.x >= x1 && m.x <= x2) { s.hoverTrack = ti; s.hoverClip = ci; break; }
                    }
                }
            }
        }
    }

    // Resize cursor: over a clip's start or end (where a drag trims it), or while trimming.
    s.trimCursor = (s.drag == Drag::ClipTrimStart || s.drag == Drag::ClipTrimEnd ||
                    s.drag == Drag::LoopStart || s.drag == Drag::LoopEnd);
    if (s.drag == Drag::None && s.hasLoop && pointInRect(g.loop, m.x, m.y) && !m.ctrlHeld) {
        const float startX = g.ruler.x + static_cast<float>(s.loopStartBeat * beatPx) - scrollXc;
        const float endX = g.ruler.x + static_cast<float>(s.loopEndBeat * beatPx) - scrollXc;
        if (std::fabs(m.x - startX) <= kLoopEdgePx || std::fabs(m.x - endX) <= kLoopEdgePx) s.trimCursor = true;
    }
    if (s.drag == Drag::None && editTracks > 0 && mixer != nullptr && pointInRect(g.lanes, m.x, m.y)) {
        const int ti = laneAt(mixer, editTracks, m.y - g.lanes.y + scrollYc);
        if (ti >= 0 &&
            !isTrackRemoved(mixer, static_cast<std::size_t>(ti))) {
            const float laneTop = g.lanes.y - scrollYc + laneOffset(mixer, static_cast<std::size_t>(ti));
            const MixerTrack& tr = mixer->trackAt(static_cast<std::size_t>(ti));
            const auto nearEdge = [&](float x1, float x2) {
                return x2 - x1 >= kMinTrimClipPx && (m.x - x1 < trimEdgePx(x2 - x1) || x2 - m.x < trimEdgePx(x2 - x1));
            };
            if (m.y >= laneTop + kClipInsetY && m.y <= laneTop + laneHeight(mixer, static_cast<std::size_t>(ti)) - kClipInsetY) {
                if (tr.isMidi()) {
                    const auto& insts = tr.midi->instances();
                    for (int ci = static_cast<int>(insts.size()) - 1; ci >= 0; --ci) {   // top-most first
                        const MidiClipInstance& c = insts[static_cast<std::size_t>(ci)];
                        const float x1 = g.lanes.x - scrollXc + static_cast<float>(c.startBeat) * beatPx;
                        const float x2 = g.lanes.x - scrollXc + static_cast<float>(c.endBeat()) * beatPx;
                        if (m.x < x1 || m.x > x2) continue;
                        s.trimCursor = nearEdge(x1, x2);
                        break;
                    }
                } else {
                    const auto& clips = tr.track->clips();
                    const float areaTop = laneTop + kClipInsetY + kClipHeaderH;
                    const bool folded = tr.collapsed;   // no fade handles
                    for (int ci = static_cast<int>(clips.size()) - 1; ci >= 0; --ci) {
                        const AudioClip& c = clips[static_cast<std::size_t>(ci)];
                        const float x1 = g.lanes.x - scrollXc + static_cast<float>(
                            static_cast<double>(c.timelineStartFrame) / framesPerBeat) * beatPx;
                        const float x2 = g.lanes.x - scrollXc + static_cast<float>(
                            static_cast<double>(c.timelineEndFrame()) / framesPerBeat) * beatPx;
                        if (m.x < x1 || m.x > x2) continue;
                        const float inPx = static_cast<float>(static_cast<double>(c.fadeInFrames) / framesPerBeat) * beatPx;
                        const float outPx = static_cast<float>(static_cast<double>(c.fadeOutFrames) / framesPerBeat) * beatPx;
                        const bool onFade = !folded && x2 - x1 >= kMinFadeClipPx &&
                            (pointInRectPad(fadeInHandle(x1, areaTop, inPx), m.x, m.y, 2.0f) ||
                             pointInRectPad(fadeOutHandle(x2, areaTop, outPx), m.x, m.y, 2.0f));   // fade handles win
                        s.trimCursor = !onFade && nearEdge(x1, x2);
                        break;
                    }
                }
            }
        }
    }

    // ---- Keyboard: undo / redo, delete, split, duplicate (UiMain only passes these when the
    // mouse is over the timeline, except undo / redo). ----
    if (s.drag == Drag::None && undo != nullptr) {
        // Undo / redo can add or take out whole tracks, which must not happen in the middle of this
        // update (the track count was read above), so UiMain does it right after.
        if (m.undoPressed) s.undoRequested = true;
        if (m.redoPressed) s.redoRequested = true;
    }
    if (s.drag == Drag::None && mixer != nullptr) {
        const auto commit = [&](std::size_t ti, std::vector<AudioClip> before, std::vector<AudioClip> after, const char* label) {
            AudioTrack& tr = *mixer->trackAt(ti).track;
            if (undo != nullptr) {
                undo->execute(std::make_unique<SetTrackClipsCommand>(tr, std::move(before), std::move(after), label));
            } else {
                tr.setClips(std::move(after));
            }
        };
        const auto commitMidi = [&](std::size_t ti, std::vector<MidiClipInstance> before,
                                    std::vector<MidiClipInstance> after, const char* label) {
            MidiTrack& mt = *mixer->trackAt(ti).midi;
            if (undo != nullptr) {
                undo->execute(std::make_unique<SetMidiInstancesCommand>(mt, std::move(before), std::move(after), label));
            } else {
                mt.setInstances(std::move(after));
            }
        };
        const bool haveSel = s.selTrack >= 0 && s.selClip >= 0 &&
                             !isTrackRemoved(mixer, static_cast<std::size_t>(s.selTrack));
        const bool selIsMidi = haveSel && mixer->trackAt(static_cast<std::size_t>(s.selTrack)).isMidi();

        if (m.deletePressed && selIsMidi) {
            const std::size_t ti = static_cast<std::size_t>(s.selTrack);
            std::vector<MidiClipInstance> before = mixer->trackAt(ti).midi->instances();
            std::vector<MidiClipInstance> after = before;
            after.erase(after.begin() + s.selClip);
            commitMidi(ti, std::move(before), std::move(after), "Delete MIDI Clip");
            s.selClip = -1;
        } else if (m.deletePressed && haveSel) {
            const std::size_t ti = static_cast<std::size_t>(s.selTrack);
            std::vector<AudioClip> before = mixer->trackAt(ti).track->clips();
            std::vector<AudioClip> after = before;
            after.erase(after.begin() + s.selClip);
            commit(ti, std::move(before), std::move(after), "Delete Clip");
            s.selClip = -1;
        }

        const bool duplicateAny = m.duplicatePressed || m.duplicateSharedPressed;
        if (duplicateAny && selIsMidi) {
            // The copy goes right after the original. Ctrl+D gives it its own copy of the notes,
            // Ctrl+Shift+D makes it play the same pattern (edit one, the other changes too).
            const std::size_t ti = static_cast<std::size_t>(s.selTrack);
            std::vector<MidiClipInstance> before = mixer->trackAt(ti).midi->instances();
            MidiClipInstance copy = before[static_cast<std::size_t>(s.selClip)];
            copy.startBeat = copy.endBeat();
            bool ok = copy.endBeat() <= static_cast<double>(kBeats);
            if (ok && m.duplicatePressed && patterns != nullptr) {
                const std::uint32_t own = clonePattern(*patterns, copy.patternId);
                if (own == kNoPattern) ok = false;   // pattern store full: do nothing
                else copy.patternId = own;
            }
            if (ok) {
                std::vector<MidiClipInstance> after = before;
                after.insert(after.begin() + s.selClip + 1, copy);
                commitMidi(ti, std::move(before), std::move(after),
                           m.duplicatePressed ? "Duplicate MIDI Clip" : "Duplicate MIDI Clip (Shared)");
                s.selClip += 1;
            }
        } else if (m.makeUniquePressed && selIsMidi && patterns != nullptr) {
            // Only clips that share their notes with another clip have anything to separate.
            const std::size_t ti = static_cast<std::size_t>(s.selTrack);
            std::vector<MidiClipInstance> before = mixer->trackAt(ti).midi->instances();
            const std::size_t ci = static_cast<std::size_t>(s.selClip);
            const std::uint32_t oldId = before[ci].patternId;
            if (patternUseCount(*mixer, oldId) > 1) {
                const std::uint32_t own = clonePattern(*patterns, oldId);
                if (own != kNoPattern) {
                    std::vector<MidiClipInstance> after = before;
                    after[ci].patternId = own;
                    commitMidi(ti, std::move(before), std::move(after), "Make Unique");
                    s.madeUniqueTrack = s.selTrack;
                    s.madeUniqueClip = s.selClip;
                    s.madeUniqueFrom = oldId;
                    s.madeUniqueTo = own;
                }
            }
        } else if (duplicateAny && haveSel) {
            const std::size_t ti = static_cast<std::size_t>(s.selTrack);
            std::vector<AudioClip> before = mixer->trackAt(ti).track->clips();
            const AudioClip& src = before[static_cast<std::size_t>(s.selClip)];
            const AudioClip copy = src.duplicate(src.timelineEndFrame());
            if (copy.timelineEndFrame() <= maxFrame) {
                std::vector<AudioClip> after = before;
                after.insert(after.begin() + s.selClip + 1, copy);
                commit(ti, std::move(before), std::move(after), "Duplicate Clip");
                s.selClip += 1;
            }
        }

        if (m.splitPressed) {
            // Split the selected clip, or the clip under the playhead on the track under the mouse.
            const std::size_t frame = transport.positionFrames();
            int ti = s.selTrack;
            if (ti < 0 && pointInRect(g.lanes, m.x, m.y)) {
                const int row = laneAt(mixer, editTracks, m.y - g.lanes.y + scrollYc);
                if (row >= 0 &&
                    !isTrackRemoved(mixer, static_cast<std::size_t>(row))) {
                    ti = row;
                }
            }
            if (ti >= 0 && static_cast<std::size_t>(ti) < editTracks &&
                !isTrackRemoved(mixer, static_cast<std::size_t>(ti)) &&
                mixer->trackAt(static_cast<std::size_t>(ti)).isMidi()) {
                // Cut the MIDI clip at the playhead into two clips that play the same pattern.
                const double beat = transport.framesToBeats(frame, sr);
                std::vector<MidiClipInstance> before = mixer->trackAt(static_cast<std::size_t>(ti)).midi->instances();
                int idx = (ti == s.selTrack) ? s.selClip : -1;
                if (idx < 0) {
                    for (std::size_t ci = 0; ci < before.size(); ++ci) {
                        if (beat > before[ci].startBeat && beat < before[ci].endBeat()) { idx = static_cast<int>(ci); break; }
                    }
                }
                if (idx >= 0 && static_cast<std::size_t>(idx) < before.size()) {
                    MidiClipInstance left = before[static_cast<std::size_t>(idx)];
                    if (beat > left.startBeat + 1e-6 && beat < left.endBeat() - 1e-6) {
                        MidiClipInstance right = left;
                        right.startBeat = beat;
                        right.offsetBeats = left.offsetBeats + (beat - left.startBeat);
                        right.lengthBeats = left.endBeat() - beat;
                        left.lengthBeats = beat - left.startBeat;
                        std::vector<MidiClipInstance> after = before;
                        after[static_cast<std::size_t>(idx)] = left;
                        after.insert(after.begin() + idx + 1, right);
                        commitMidi(static_cast<std::size_t>(ti), std::move(before), std::move(after), "Split MIDI Clip");
                        s.selTrack = ti;
                        s.selClip = idx;
                    }
                }
            } else if (ti >= 0 && static_cast<std::size_t>(ti) < editTracks &&
                       !isTrackRemoved(mixer, static_cast<std::size_t>(ti))) {
                std::vector<AudioClip> before = mixer->trackAt(static_cast<std::size_t>(ti)).track->clips();
                int idx = (ti == s.selTrack) ? s.selClip : -1;
                if (idx < 0) {
                    for (std::size_t ci = 0; ci < before.size(); ++ci) {
                        if (before[ci].containsFrame(frame)) { idx = static_cast<int>(ci); break; }
                    }
                }
                if (idx >= 0) {
                    AudioClip left = before[static_cast<std::size_t>(idx)];
                    if (const auto right = left.splitAt(frame)) {
                        std::vector<AudioClip> after = before;
                        after[static_cast<std::size_t>(idx)] = left;
                        after.insert(after.begin() + idx + 1, *right);
                        commit(static_cast<std::size_t>(ti), std::move(before), std::move(after), "Split Clip");
                        s.selTrack = ti;
                        s.selClip = idx;
                    }
                }
            }
        }
    }

    // Follow: while playing, bring the playhead back into view by turning the page (it lands a tenth
    // in from the left). Scrolling sideways by hand pauses it until the next play, so it never fights you.
    {
        const bool playing = transport.isPlaying();
        if (playing && !s.wasPlaying) s.followPaused = false;
        s.wasPlaying = playing;
        if (s.drag == TimelineState::Drag::HScroll || (m.wheelX != 0.0f && pointInRect(g.outer, m.x, m.y))) {
            if (playing) s.followPaused = true;
        }
        if (s.follow && playing && !s.followPaused && s.drag == TimelineState::Drag::None && !s.zoomSliderDrag) {
            const double playBeat = transport.framesToBeats(transport.positionFrames(), sr);
            const float px = static_cast<float>(playBeat * static_cast<double>(beatPx));
            if (px < s.targetScrollX || px > s.targetScrollX + g.lanes.w) {
                s.targetScrollX = std::clamp(px - g.lanes.w * 0.1f, 0.0f, g.maxScrollX);
            }
        }
    }

    glideTo(s.scrollX, s.targetScrollX, dtSec);
    glideTo(s.scrollY, s.targetScrollY, dtSec);
    glideTo(s.scrollYb, s.targetScrollYb, dtSec);
}

// ---- Drawing ----

void TimelineWidget::render(
    QuadBatch& batch,
    const UiSnapshot& snapshot,
    const TimelineState& state,
    const Mixer* mixer,
    const MidiPatternStore* patterns,
    const FontAtlas& font,
    const FontAtlas& smallFont,
    const IconAtlas& icons,
    std::vector<GlyphQuadPx>& glyphScratch,
    RectPx bounds,
    int viewportW,
    int viewportH,
    ScissorGuard::GlEnableFn glEnableFn,
    ScissorGuard::GlDisableFn glDisableFn,
    ScissorGuard::GlScissorFn glScissorFn
) const noexcept {
    if (viewportW <= 0 || viewportH <= 0 || bounds.w <= 0.0f || bounds.h <= 0.0f) return;

    drawClippedRegion(
        batch, bounds, viewportW, viewportH, glEnableFn, glDisableFn, glScissorFn,
        [&](QuadBatch& clippedBatch) noexcept {
            const Painter paint{clippedBatch, viewportW, viewportH};
            const TextPainter words{paint, font, glyphScratch};
            const TextPainter smallWords{paint, smallFont, glyphScratch};

            const std::size_t tracks = (mixer != nullptr) ? mixer->trackCount() : 0;
            const std::size_t owners = ownerCountOf(mixer);   // the tracks, then the return buses
            const float beatPx = std::clamp(state.pxPerBeat, kMinBeatPx, kMaxBeatPx);
            const Geo g = computeGeo(bounds, tracks, beatPx, mixer, state.busPaneFrac);
            const float scrollX = std::clamp(state.scrollX, 0.0f, g.maxScrollX);
            const float scrollY = std::clamp(state.scrollY, 0.0f, g.maxScrollY);
            const float scrollYb = std::clamp(state.scrollYb, 0.0f, g.busMaxScrollY);

            // Musical time -> pixels
            const double sampleRate = snapshot.sampleRate > 0 ? static_cast<double>(snapshot.sampleRate) : 48000.0;
            const double framesPerBeat = sampleRate * 60.0 / std::max(20.0, snapshot.bpm);
            const double framesPerPixel = framesPerBeat / beatPx;
            const int beatsPerBar = std::max(1, snapshot.beatsPerBar);
            const float playheadPx = static_cast<float>(snapshot.songPosBeats * beatPx);

            // 1. Panel, title
            paint.fill(bounds, bounds, theme::kPaper);
            paint.outline(bounds, bounds, theme::kInk);
            fillHairlineH(paint, bounds.x, bounds.y + kTitleH, bounds.w, bounds, theme::kInk);

            // Zoom slider (left of the title): a groove, the part up to the handle in ink, the handle.
            {
                const RectPx sl = zoomSliderRect(bounds);
                if (sl.w > 0.0f) {
                    const float t = std::clamp(std::log(beatPx / kMinBeatPx) / std::log(kMaxBeatPx / kMinBeatPx), 0.0f, 1.0f);
                    const float hx = std::floor(sl.x + t * (sl.w - kSliderHandleW));
                    const float cy = std::floor(sl.y + sl.h * 0.5f);
                    paint.fill(RectPx{sl.x, cy - 1.0f, sl.w, 2.0f}, bounds, theme::kGrid);
                    paint.fill(RectPx{sl.x, cy - 1.0f, hx - sl.x, 2.0f}, bounds, theme::kInk);
                    paint.fill(RectPx{hx, sl.y + 2.0f, kSliderHandleW, sl.h - 4.0f}, bounds, theme::kInk);
                }
            }

            // Toolbar right of the slider: SNAP choices (the current one filled), FOLLOW (filled = on), zoom.
            {
                const TitleBar tb = titleBar(bounds);
                if (tb.snapLabel.w > 0.0f) smallWords.centred("SNAP", tb.snapLabel, bounds, theme::kSoft);
                if (tb.snapButton.w > 0.0f) {   // the current snap, and a small arrow
                    paint.outline(tb.snapButton, bounds, theme::kInk);
                    smallWords.centred(snapName(state.snapIndex),
                                       RectPx{tb.snapButton.x, tb.snapButton.y, tb.snapButton.w - 16.0f, tb.snapButton.h},
                                       bounds, theme::kInk);
                    drawFoldArrow(paint, RectPx{tb.snapButton.x + tb.snapButton.w - 18.0f, tb.snapButton.y, 14.0f, tb.snapButton.h},
                                  bounds, false, theme::kInk);
                }
                if (tb.follow.w > 0.0f) {
                    if (state.follow) paint.fill(tb.follow, bounds, theme::kInk);
                    paint.outline(tb.follow, bounds, theme::kInk);
                    smallWords.centred("FOLLOW", tb.follow, bounds, state.follow ? theme::kPaper : theme::kInk);
                }
                if (tb.loop.w > 0.0f) {
                    const bool on = state.hasLoop && state.loopOn;
                    if (on) paint.fill(tb.loop, bounds, theme::kInk);
                    paint.outline(tb.loop, bounds, state.hasLoop ? theme::kInk : theme::kSoft);
                    const ColorRgb loopCol = on ? theme::kPaper : (state.hasLoop ? theme::kInk : theme::kSoft);
                    // The icon on the left, the label centred in what is left.
                    constexpr float kLoopIconSlotW = 22.0f;
                    icons.drawInSlot(paint.batch, IconId::Loop, RectPx{tb.loop.x, tb.loop.y, kLoopIconSlotW, tb.loop.h},
                                     paint.vw, paint.vh, loopCol);
                    smallWords.centred("LOOP", RectPx{tb.loop.x + kLoopIconSlotW, tb.loop.y, tb.loop.w - kLoopIconSlotW, tb.loop.h},
                                       bounds, loopCol);
                }
                if (tb.readout.w > 0.0f) {
                    const std::string zoomText = std::to_string(static_cast<int>(std::lround(beatPx))) + " px/beat";
                    smallWords.centred(zoomText.c_str(), tb.readout, bounds, theme::kSoft);
                }
            }

            // 2. Lanes: grid, clips, playhead
            {
                const RectPx& view = g.lanes;
                const float originX = view.x - scrollX;   // where beat 0 / track 0 is on screen
                const float originY = view.y - scrollY;

                // The grid, the selected range and the loop region of one pane: tints behind the clips, edge lines for
                // the loop. `lineTop` is where its content starts on screen (scroll included), `contentH` how tall it is.
                const auto beatToX = [&](double b) { return originX + static_cast<float>(b * static_cast<double>(beatPx)); };
                const auto drawBackdrop = [&](const RectPx& pane, float lineTop, float contentH) {
                    const int firstBeat = std::max(0, static_cast<int>(std::floor(scrollX / beatPx)));
                    const int lastBeat = std::min(kBeats, static_cast<int>(std::ceil((scrollX + pane.w) / beatPx)));
                    for (int beat = firstBeat; beat <= lastBeat; ++beat) {
                        if (beatPx < 8.0f && beat % beatsPerBar != 0) continue;   // too dense: bar lines only
                        const float x = originX + static_cast<float>(beat) * beatPx;
                        fillHairlineV(paint, x, lineTop, contentH, pane, (beat % beatsPerBar == 0) ? theme::kSoft : theme::kGrid);
                    }
                    // The tints are half see-through (so the beat lines show in them); the colour is pushed twice as far from
                    // the paper, which gives the same look as the solid tint had on the empty lane.
                    const auto seeThrough = [](ColorRgb t) {
                        const auto f = [](float tv, float pv) { return std::clamp(pv + (tv - pv) * 2.0f, 0.0f, 1.0f); };
                        return ColorRgb{f(t.r, theme::kPaper.r), f(t.g, theme::kPaper.g), f(t.b, theme::kPaper.b)};
                    };
                    if (state.hasSel) {
                        paint.fillAlpha(RectPx{beatToX(state.selStartBeat), pane.y, static_cast<float>((state.selEndBeat - state.selStartBeat) * static_cast<double>(beatPx)), pane.h},
                                        pane, seeThrough(theme::kSelTint), 0.5f);
                    }
                    if (state.hasLoop) {
                        // Whole pixels, 1 px edges: the same rule as the grid lines.
                        const float lx1 = std::floor(beatToX(state.loopStartBeat));
                        const float lx2 = std::floor(beatToX(state.loopEndBeat));
                        if (state.loopOn) paint.fillAlpha(RectPx{lx1, pane.y, lx2 - lx1 + 1.0f, pane.h}, pane, seeThrough(theme::kLoopTint), 0.5f);
                        const ColorRgb edge = state.loopOn ? theme::kInk : theme::kSoft;
                        fillHairlineV(paint, lx1, pane.y, pane.h, pane, edge);
                        fillHairlineV(paint, lx2, pane.y, pane.h, pane, edge);
                    }
                };
                drawBackdrop(view, originY, g.totalH);

                for (std::size_t i = 0; i < tracks; ++i) {
                    const float laneH = laneHeight(mixer, i);
                    const float top = originY + laneOffset(mixer, i);
                    if (top + stackHeight(mixer, i) < view.y || top > view.y + view.h) continue;   // off screen
                    // In a folded lane a clip is one plain bar with its name: no waveform, notes or fades.
                    const bool folded = mixer->trackAt(i).collapsed;
                    const float clipHeaderH = folded ? laneH - 2.0f * kClipInsetY : kClipHeaderH;

                    fillHairlineH(paint, originX, top + laneH, g.totalW, view, theme::kSoft);
                    if (isTrackRemoved(mixer, i)) continue;

                    if (mixer->trackAt(i).isMidi()) {
                        const auto& insts = mixer->trackAt(i).midi->instances();
                        for (std::size_t ci = 0; ci < insts.size(); ++ci) {
                            const MidiClipInstance& inst = insts[ci];
                            const bool selected = static_cast<int>(i) == state.selTrack &&
                                                  static_cast<int>(ci) == state.selClip;
                            const float x1 = originX + static_cast<float>(inst.startBeat) * beatPx;
                            const float x2 = originX + static_cast<float>(inst.endBeat()) * beatPx;
                            if (x2 < view.x || x1 > view.x + view.w) continue;       // off screen

                            const RectPx box{x1, top + kClipInsetY, x2 - x1, laneH - 2.0f * kClipInsetY};
                            const RectPx header{box.x, box.y, box.w, clipHeaderH};
                            paint.fill(header, view, selected ? theme::kInk : trackHeaderColour(*mixer, i));
                            // The body is half paper: the beat lines, the selected range and the loop show through, dimmed.
                            paint.fillAlpha(RectPx{box.x, header.y + header.h, box.w, box.y + box.h - header.y - header.h}, view, clipBodyColour(*mixer, i), kClipBodyAlpha);
                            paint.outline(box, view, theme::kInk);
                            if (selected && box.w > 4.0f && box.h > 4.0f) {
                                paint.outline(RectPx{box.x + 1.0f, box.y + 1.0f, box.w - 2.0f, box.h - 2.0f}, view, theme::kInk);
                            }

                            const bool known = patterns != nullptr && patterns->valid(inst.patternId);

                            // Two linked squares: another clip plays the same notes.
                            const bool shared = known && box.w >= 48.0f &&
                                                patternUseCount(*mixer, inst.patternId) > 1;
                            if (shared) {
                                const ColorRgb ic = selected ? theme::kPaper : theme::kInk;
                                const float ix = box.x + box.w - 15.0f;
                                const float iy = header.y + 3.0f;
                                paint.outline(RectPx{ix, iy, 7.0f, 6.0f}, view, ic);
                                paint.outline(RectPx{ix + 4.0f, iy, 7.0f, 6.0f}, view, ic);
                            }

                            RectPx textArea{};
                            if (intersect(RectPx{header.x + 1.0f, header.y, header.w - 2.0f - (shared ? 15.0f : 0.0f), header.h},
                                          view, textArea)) {
                                const std::string& name = known ? patterns->name(inst.patternId)
                                                                : mixer->trackAt(i).track->name();
                                smallWords.text(
                                    name.c_str(),
                                    std::floor(std::max(box.x, view.x) + kClipTextPad),
                                    std::floor(header.y + 1.0f),
                                    textArea, selected ? theme::kPaper : theme::kInk);
                            }

                            RectPx body{box.x + 1.0f, header.y + header.h, box.w - 2.0f, box.y + box.h - header.y - header.h - 1.0f};
                            if (!folded) {
                                drawMidiNotes(paint, inst, known ? &patterns->pattern(inst.patternId) : nullptr,
                                              body, x1, beatPx, view);
                            }
                        }
                        continue;
                    }

                    const auto& trackClips = mixer->trackAt(i).track->clips();
                    for (std::size_t ci = 0; ci < trackClips.size(); ++ci) {
                        const AudioClip& clip = trackClips[ci];
                        const bool selected = static_cast<int>(i) == state.selTrack &&
                                              static_cast<int>(ci) == state.selClip;
                        const float x1 = originX + static_cast<float>(
                            static_cast<double>(clip.timelineStartFrame) / framesPerBeat) * beatPx;
                        const float x2 = originX + static_cast<float>(
                            static_cast<double>(clip.timelineEndFrame()) / framesPerBeat) * beatPx;
                        if (x2 < view.x || x1 > view.x + view.w) continue;       // off screen

                        const RectPx box{x1, top + kClipInsetY, x2 - x1, laneH - 2.0f * kClipInsetY};
                        const RectPx header{box.x, box.y, box.w, clipHeaderH};
                        paint.fill(header, view, selected ? theme::kInk : trackHeaderColour(*mixer, i));
                        // The body is half paper: the beat lines, the selected range and the loop show through, dimmed.
                        paint.fillAlpha(RectPx{box.x, header.y + header.h, box.w, box.y + box.h - header.y - header.h}, view, clipBodyColour(*mixer, i), kClipBodyAlpha);
                        paint.outline(box, view, theme::kInk);
                        if (selected && box.w > 4.0f && box.h > 4.0f) {
                            paint.outline(RectPx{box.x + 1.0f, box.y + 1.0f, box.w - 2.0f, box.h - 2.0f}, view, theme::kInk);
                        }

                        // Name: cut off at the clip's edges, and kept in view while the clip
                        // is partly scrolled off to the left.
                        RectPx textArea{};
                        if (clip.data != nullptr &&
                            intersect(RectPx{header.x + 1.0f, header.y, header.w - 2.0f, header.h}, view, textArea)) {
                            const std::string& name = clip.data->name().empty()
                                ? mixer->trackAt(i).track->name()
                                : clip.data->name();
                            smallWords.text(
                                name.c_str(),
                                std::floor(std::max(box.x, view.x) + kClipTextPad),
                                std::floor(header.y + 1.0f),
                                textArea, selected ? theme::kPaper : theme::kInk
                                );
                            }

                        const float areaTop = header.y + header.h;
                        if (!folded) {
                            drawWaveform(paint, clip, x1, x2, areaTop, box.y + box.h, framesPerPixel, view);
                            drawFades(paint, clip, x1, x2, areaTop, box.y + box.h - 1.0f, framesPerPixel, view);
                        }

                        // Fade handles: on the selected clip and the one under the mouse.
                        const bool hovered = state.drag == Drag::None &&
                            static_cast<int>(i) == state.hoverTrack && static_cast<int>(ci) == state.hoverClip;
                        if (!folded && (selected || hovered) && box.w >= kMinFadeClipPx) {
                            const float inPx = static_cast<float>(static_cast<double>(clip.fadeInFrames) / framesPerBeat) * beatPx;
                            const float outPx = static_cast<float>(static_cast<double>(clip.fadeOutFrames) / framesPerBeat) * beatPx;
                            const RectPx hin = fadeInHandle(x1, areaTop, inPx);
                            const RectPx hout = fadeOutHandle(x2, areaTop, outPx);
                            const bool dragIn = selected && state.drag == Drag::FadeIn;
                            const bool dragOut = selected && state.drag == Drag::FadeOut;
                            paint.fill(hin, view, dragIn ? theme::kInk : theme::kPaper);
                            paint.outline(hin, view, theme::kInk);
                            paint.fill(hout, view, dragOut ? theme::kInk : theme::kPaper);
                            paint.outline(hout, view, theme::kInk);
                        }
                    }
                }

                // Owners `from` .. `to` in one pane (`paneView`; `paneOriginY` is where the owners' stack would start):
                // the return buses' and the master's rows (name side only: they have no clips), then the automation
                // lanes under the open tracks, buses and master.
                const auto drawOwners = [&](const RectPx& view, float originY, std::size_t from, std::size_t to) {
                for (std::size_t i = std::max(from, tracks); i < to; ++i) {
                    const float by = originY + laneOffset(mixer, i);
                    if (by + kBusRowH < view.y || by > view.y + view.h) continue;
                    paint.fill(RectPx{originX, by, g.totalW, kBusRowH}, view, theme::kGrid);
                    fillHairlineH(paint, originX, by + kBusRowH - 1.0f, g.totalW, view, theme::kSoft);
                }

                // Automation lanes under the open tracks and buses.
                for (std::size_t i = from; i < to; ++i) {
                    const float ah = autoHeight(mixer, i);
                    if (ah <= 0.0f) continue;
                    const float aTop = originY + laneOffset(mixer, i) + laneHeight(mixer, i);
                    if (aTop + ah < view.y || aTop > view.y + view.h) continue;   // off screen
                    const auto& lanes = rigAt(*mixer, i).entries();
                    paint.fill(RectPx{originX, aTop, g.totalW, ah}, view, theme::kPaper);
                    fillHairlineH(paint, originX, aTop, g.totalW, view, theme::kSoft);   // between the track's lane and its automation
                    fillHairlineH(paint, originX, aTop + ah - 1.0f, g.totalW, view, theme::kSoft);   // under the "+ lane" row
                    const std::uint8_t col = isBusOwner(*mixer, i) ? 0 : mixer->trackAt(i).colour;
                    const ColorRgb tint = (col > 0 && col < kTrackColourCount) ? kTrackColours[col] : theme::kShade;
                    for (std::size_t j = 0; j < lanes.size(); ++j) {
                        const RectPx row{originX, aTop + static_cast<float>(j) * kAutoRowH, g.totalW, kAutoRowH};
                        if (row.y + row.h < view.y || row.y > view.y + view.h) continue;
                        const int ti = static_cast<int>(i);
                        const int tj = static_cast<int>(j);
                        int hot = -1;
                        int hotHandle = -1;
                        int hotItem = -1;
                        std::uint32_t hotPattern = 0;
                        if (state.drag == Drag::AutoPoint) {
                            if (state.autoTrack == ti && state.autoLane == tj) {
                                (state.autoTension ? hotHandle : hot) = state.autoPoint;
                                hotPattern = state.autoPattern;   // (every item that shares the pattern shows it)
                            }
                        } else if (state.autoHoverTrack == ti && state.autoHoverLane == tj) {
                            hot = state.autoHoverPoint;
                            hotHandle = state.autoHoverHandle;
                            hotItem = state.autoHoverItem;
                        }
                        const auto* takes = state.recorder != nullptr
                            ? state.recorder->takesFor(recorderOwnerAt(*mixer, i), lanes[j].lane.id()) : nullptr;
                        drawAutomationLane(paint, lanes[j].lane, infoAt(*mixer, i, lanes[j].target), row, view, originX, beatPx, tint, hot, hotHandle, hotItem, hotPattern, takes, beatsPerBar, state.autoSelTrack == ti && state.autoSelLane == tj);
                    }
                }
                };
                drawOwners(view, originY, 0, tracks);

                // The take being recorded: a red clip that grows with the playhead, with the wave (audio) or the notes
                // (MIDI) so far.
                const auto drawRecBox = [&](std::size_t rt, double startBeat, RectPx& boxOut, bool& foldedOut) {
                    const float laneH = laneHeight(mixer, rt);
                    const float top = originY + laneOffset(mixer, rt);
                    const float x1 = originX + static_cast<float>(startBeat * static_cast<double>(beatPx));
                    const float x2 = std::max(x1 + 3.0f, originX + playheadPx);
                    const RectPx box{x1, top + kClipInsetY, x2 - x1, laneH - 2.0f * kClipInsetY};
                    const bool foldedLane = mixer->trackAt(rt).collapsed;
                    const float headerH = foldedLane ? box.h : kClipHeaderH;
                    paint.fill(box, view, theme::kPaper);
                    paint.fill(RectPx{box.x, box.y, box.w, headerH}, view, theme::kLoud);
                    paint.outline(box, view, theme::kLoud);
                    RectPx textArea{};
                    if (intersect(RectPx{box.x + 1.0f, box.y, box.w - 2.0f, headerH}, view, textArea)) {
                        smallWords.text("REC", std::floor(std::max(box.x, view.x) + kClipTextPad), std::floor(box.y + 1.0f), textArea, theme::kPaper);
                    }
                    boxOut = box;
                    foldedOut = foldedLane;
                };
                for (const TimelineState::RecTake& rec : state.recTakes) {
                    if (rec.track < 0 || static_cast<std::size_t>(rec.track) >= tracks || rec.peakBeats <= 0.0) continue;
                    RectPx box{};
                    bool foldedLane = false;
                    drawRecBox(static_cast<std::size_t>(rec.track), rec.startBeat, box, foldedLane);
                    const float x1 = box.x;
                    const float x2 = box.x + box.w;
                    if (!foldedLane) {
                        const float areaTop = box.y + kClipHeaderH;
                        const float middle = (areaTop + box.y + box.h) * 0.5f;
                        const float half = (box.y + box.h - areaTop) * 0.5f - 4.0f;
                        constexpr float kColStepPx = 3.0f;
                        const float pxPerPeak = static_cast<float>(rec.peakBeats * static_cast<double>(beatPx));
                        const float firstX = x1 + 2.0f;
                        const float lastX = std::min(x2 - 2.0f, view.x + view.w);
                        int k = static_cast<int>(std::max(0.0f, std::floor((view.x - firstX) / kColStepPx)));
                        for (float x = firstX + kColStepPx * static_cast<float>(k); x < lastX; x += kColStepPx) {
                            const std::size_t idx = rec.peakSkip + static_cast<std::size_t>(std::max(0.0f, (x - x1) / std::max(pxPerPeak, 1.0e-3f)));
                            if (idx >= rec.peaks.size()) break;
                            // (a column is wider than one value when zoomed out: take the loudest of the values under it)
                            const std::size_t idx2 = std::min(rec.peaks.size(), rec.peakSkip + static_cast<std::size_t>((x + kColStepPx - x1) / std::max(pxPerPeak, 1.0e-3f)) + 1);
                            float peak = 0.0f;
                            for (std::size_t q = idx; q < idx2; ++q) peak = std::max(peak, rec.peaks[q]);
                            const float h = std::pow(std::min(peak, 1.0f), 0.85f) * std::max(0.0f, half - 1.0f) + 0.5f;
                            fillHairlineV(paint, x, middle - h, 2.0f * h, view, theme::kShade);
                        }
                    }
                }
                for (const TimelineState::MidiRecTake& mrec : state.midiRecTakes) {
                    if (mrec.track < 0 || static_cast<std::size_t>(mrec.track) >= tracks) continue;
                    RectPx box{};
                    bool foldedLane = false;
                    drawRecBox(static_cast<std::size_t>(mrec.track), mrec.startBeat, box, foldedLane);
                    if (!foldedLane && !mrec.notes.empty()) {
                        const RectPx area{box.x, box.y + kClipHeaderH, box.w, box.h - kClipHeaderH};
                        const double nowBeats = static_cast<double>(box.w) / std::max(1.0e-3, static_cast<double>(beatPx));
                        int lowest = 127;
                        int highest = 0;
                        for (const MidiNote& n : mrec.notes) {
                            lowest = std::min(lowest, static_cast<int>(n.pitch));
                            highest = std::max(highest, static_cast<int>(n.pitch));
                        }
                        int span = highest - lowest + 1;
                        constexpr int kMinSpan = 12;
                        if (span < kMinSpan) {
                            lowest = std::max(0, lowest - (kMinSpan - span) / 2);
                            span = kMinSpan;
                        }
                        const float usableH = std::max(1.0f, area.h - 4.0f);
                        const float rowH = std::clamp(std::floor(usableH / static_cast<float>(span)), 1.0f, 4.0f);
                        const float bottom = area.y + area.h - 2.0f;
                        for (const MidiNote& n : mrec.notes) {
                            const double end = n.durationBeats < 0.0 ? std::max(nowBeats, n.startBeat) : n.startBeat + n.durationBeats;
                            const float nx = box.x + static_cast<float>(n.startBeat) * beatPx;
                            const float nw = std::max(1.0f, static_cast<float>(end - n.startBeat) * beatPx - 1.0f);
                            const float ny = bottom - static_cast<float>(static_cast<int>(n.pitch) - lowest + 1) * rowH;
                            paint.fill(RectPx{nx, ny, nw, std::max(1.0f, rowH - (rowH > 2.0f ? 1.0f : 0.0f))}, area, theme::kShade);
                        }
                    }
                }

                // A file being dragged in from the browser: a bar where it would start, on its lane.
                if (state.dropTrack >= 0 && static_cast<std::size_t>(state.dropTrack) < tracks) {
                    const float ly = originY + laneOffset(mixer, static_cast<std::size_t>(state.dropTrack));
                    const float lh = laneHeight(mixer, static_cast<std::size_t>(state.dropTrack));
                    const float dx = std::floor(originX + static_cast<float>(state.dropBeat * static_cast<double>(beatPx)));
                    paint.outline(RectPx{view.x, ly, view.w, lh}, view, theme::kInk);
                    paint.fill(RectPx{dx, ly, 2.0f, lh}, view, theme::kInk);
                }

                const float phX = std::floor(originX + playheadPx);
                paint.fill(RectPx{phX, originY, 1.0f, g.totalH}, view, theme::kPlayhead);   // 1 px, on a whole pixel

                // The bus pane under the tracks: the return buses and the master, scrolling on their own.
                if (g.busLanes.h > 0.0f) {
                    const RectPx& bview = g.busLanes;
                    const float bTop = bview.y - scrollYb;   // where the bus rows start on screen
                    drawBackdrop(bview, bTop, g.busTotalH);
                    drawOwners(bview, bTop - g.busBase, tracks, owners);
                    paint.fill(RectPx{phX, bTop, 1.0f, g.busTotalH}, bview, theme::kPlayhead);
                    fillHairlineH(paint, bounds.x, bview.y - kPaneGap * 0.5f, bounds.w, bounds, theme::kInk);   // between the two panes
                }
            }

            // 3. Scrollbars (the vertical one is always there)
            {
                paint.fill(g.vbar, g.vbar, kScrollTrack);
                const Thumb t = thumbFor(g.vbar.y, g.vbar.h, scrollY, g.maxScrollY, g.lanes.h, g.totalH);
                paint.fill(RectPx{g.vbar.x + 2.0f, t.start + 1.0f, g.vbar.w - 4.0f, t.len - 2.0f}, g.vbar,
                           state.drag == Drag::VScroll ? kScrollGrabActive : kScrollGrab);

                if (g.busVbar.h > 0.0f) {
                    paint.fill(g.busVbar, g.busVbar, kScrollTrack);
                    const Thumb bt = thumbFor(g.busVbar.y, g.busVbar.h, scrollYb, g.busMaxScrollY, g.busLanes.h, g.busTotalH);
                    paint.fill(RectPx{g.busVbar.x + 2.0f, bt.start + 1.0f, g.busVbar.w - 4.0f, bt.len - 2.0f}, g.busVbar,
                               state.drag == Drag::VScrollBus ? kScrollGrabActive : kScrollGrab);
                }

                if (g.hasH) {
                    paint.fill(g.corner, g.corner, kScrollTrack);   // reserved for + Track / zoom later
                    paint.fill(g.hbar, g.hbar, kScrollTrack);
                    const Thumb h = thumbFor(g.hbar.x, g.hbar.w, scrollX, g.maxScrollX, g.lanes.w, g.totalW);
                    paint.fill(RectPx{h.start + 1.0f, g.hbar.y + 2.0f, h.len - 2.0f, g.hbar.h - 4.0f}, g.hbar,
                               state.drag == Drag::HScroll ? kScrollGrabActive : kScrollGrab);
                }
            }

            // The value of the automation point being dragged, beside the mouse.
            if (state.autoReadShown && state.autoReadText[0] != '\0') {
                const float tw = font.measureTextWidth(state.autoReadText);
                const float lineH = font.ascent() - font.descent();
                RectPx box{state.autoReadX + 14.0f, state.autoReadY - lineH - 10.0f, tw + 10.0f, lineH + 4.0f};
                if (box.x + box.w > g.lanes.x + g.lanes.w) box.x = state.autoReadX - 14.0f - box.w;   // no room on the right
                if (box.y < g.lanes.y) box.y = state.autoReadY + 14.0f;                               // none above
                paint.fill(box, g.lanes, theme::kPaper);
                paint.outline(box, g.lanes, theme::kInk);
                words.text(state.autoReadText, box.x + 5.0f, box.y + 2.0f, box, theme::kInk);
            }

            // 4. Ruler: bar lines, bar numbers, playhead marker
            {
                const RectPx& ruler = g.ruler;
                const auto rulerX = [&](double b) { return ruler.x + static_cast<float>(b * static_cast<double>(beatPx)) - scrollX; };
                if (state.hasSel) {
                    paint.fill(RectPx{rulerX(state.selStartBeat), ruler.y, static_cast<float>((state.selEndBeat - state.selStartBeat) * static_cast<double>(beatPx)), kRulerH},
                               ruler, theme::kSelTint);
                }
                // The strip above the ruler: markers / flags will go here (placeholder, a quiet bar for now).
                // (from the second row down: the first one is the line under the title)
                paint.fill(RectPx{g.marker.x, g.marker.y + 1.0f, g.marker.w, g.marker.h - 1.0f}, g.marker, theme::kBar);
                fillHairlineH(paint, g.marker.x, g.marker.y + kMarkerH - 1.0f, g.marker.w, g.marker, theme::kSoft);

                // The strip below the ruler: the loop band, solid when on, outlined when off.
                fillHairlineH(paint, g.loop.x, g.loop.y, g.loop.w, g.loop, theme::kSoft);
                if (state.hasLoop) {
                    const float bx1 = std::floor(rulerX(state.loopStartBeat));
                    const float bx2 = std::floor(rulerX(state.loopEndBeat));
                    const RectPx band{bx1, g.loop.y + 3.0f, bx2 - bx1 + 1.0f, kLoopH - 6.0f};   // whole pixels, like the lane edges
                    if (state.loopOn) paint.fill(band, g.loop, theme::kInk);
                    else paint.outline(band, g.loop, theme::kSoft);
                }

                // Zoomed out, only every 2nd / 4th / 8th ... bar gets a number.
                int barStep = 1;
                while (barStep < 64 && beatPx * static_cast<float>(beatsPerBar * barStep) < 36.0f) barStep *= 2;
                const int firstBar = std::max(0, static_cast<int>(std::floor(scrollX / (beatPx * static_cast<float>(beatsPerBar * barStep)))));
                for (int beat = firstBar * beatsPerBar * barStep; beat < kBeats; beat += beatsPerBar * barStep) {
                    const float x = ruler.x + static_cast<float>(beat) * beatPx - scrollX;
                    if (x > ruler.x + ruler.w) break;

                    char number[16];
                    std::snprintf(number, sizeof number, "%d", beat / beatsPerBar + 1);
                    fillHairlineV(paint, x, ruler.y + 4.0f, kRulerH - 4.0f, ruler, theme::kInk);
                    words.text(number, x + 5.0f, ruler.y + 5.0f, ruler, theme::kInk);
                }

                // Little downward triangle on the playhead's pixel: 12 rows, two rows per width, odd widths
                // (13 down to 3) so it stays centred on the 1 px line and every edge is on a whole pixel.
                const float lineX = std::floor(ruler.x + playheadPx - scrollX);
                for (int row = 0; row < 12; ++row) {
                    const float half = static_cast<float>(6 - row / 2);
                    paint.fill(RectPx{lineX - half, ruler.y + 12.0f + static_cast<float>(row), 2.0f * half + 1.0f, 1.0f},
                               ruler, theme::kPlayhead);
                }
                // The line goes on through the loop strip, over the loop band (drawn above).
                paint.fill(RectPx{lineX, g.loop.y, 1.0f, kLoopH}, RectPx{ruler.x, g.loop.y, ruler.w, kLoopH},
                           theme::kPlayhead);
            }
            fillHairlineH(paint, bounds.x, bounds.y + kLanesTop, bounds.w, bounds, theme::kInk);

            // 5. Track names, following the vertical scroll
            for (std::size_t i = 0; i < tracks; ++i) {
                const float laneH = laneHeight(mixer, i);
                const float top = g.heads.y + laneOffset(mixer, i) - scrollY;
                if (top + stackHeight(mixer, i) < g.heads.y || top > g.heads.y + g.heads.h) continue;

                fillHairlineH(paint, g.heads.x, top + laneH, kHeadW, g.heads, theme::kSoft);
                if (isTrackRemoved(mixer, i)) continue;

                // The selected track's header gets a light tint behind everything.
                if (static_cast<int>(i) == state.selTrack) {
                    paint.fill(RectPx{g.heads.x + 1.0f, top + 1.0f, kHeadW - 1.0f, laneH - 1.0f}, g.heads,
                               theme::kHeadSel);
                }

                constexpr float kHeadPadLeft = kHeadPadLeftC;
                constexpr float kHeadPadRight = 8.0f;
                const float textX = g.heads.x + kHeadPadLeft;
                // The name stops short of the fold arrow.
                const float availW = std::max(0.0f, kHeadW - kHeadPadLeft - kHeadPadRight - kFoldW);
                const std::string fittedTrackName = fitTextCached(
                    font,
                    mixer->trackAt(i).track->name(),
                    availW,
                    EllipsisMode::End
                );

                if (static_cast<int>(i) == state.renameTrack && !state.renameInMixer) {
                    // The name as a text box: the text scrolls so the cursor stays visible.
                    const RectPx box{textX - 4.0f, top + 3.0f, availW + 8.0f, 21.0f};
                    paint.fill(box, g.heads, theme::kPaper);
                    paint.outline(box, g.heads, theme::kInk);
                    const std::string& txt = state.renameText;
                    const std::size_t cur = std::min(state.renameCursor, txt.size());
                    const std::size_t anc = std::min(state.renameAnchor, txt.size());
                    const auto widthTo = [&](std::size_t bytes) {
                        return font.measureTextWidth(txt.substr(0, bytes).c_str());
                    };
                    const float toCursor = widthTo(cur);
                    const float shift = std::max(0.0f, toCursor - (availW - 2.0f));

                    // For the mouse (next frame): the box, the text origin, and every caret position.
                    state.renameBoxX = box.x; state.renameBoxY = box.y;
                    state.renameBoxW = box.w; state.renameBoxH = box.h;
                    state.renameOriginX = textX - shift;
                    state.renameStops.clear();
                    state.renameStopW.clear();
                    for (std::size_t b = 0;;) {
                        state.renameStops.push_back(b);
                        state.renameStopW.push_back(widthTo(b));
                        if (b >= txt.size()) break;
                        ++b;
                        while (b < txt.size() && (static_cast<unsigned char>(txt[b]) & 0xC0u) == 0x80u) ++b;
                    }

                    RectPx inner{};
                    if (intersect(RectPx{box.x + 1.0f, box.y + 1.0f, box.w - 2.0f, box.h - 2.0f}, g.heads, inner)) {
                        if (cur != anc) {   // the selection, behind the text
                            const float x0 = textX - shift + widthTo(std::min(cur, anc));
                            const float x1 = textX - shift + widthTo(std::max(cur, anc));
                            paint.fill(RectPx{std::floor(x0), top + 5.0f, std::ceil(x1) - std::floor(x0), 16.0f},
                                       inner, theme::kGrid);
                        }
                        words.text(txt.c_str(), textX - shift, top + 6.0f, inner, theme::kInk);
                        paint.fill(RectPx{std::floor(textX - shift + toCursor), top + 6.0f, 1.0f, 14.0f}, inner, theme::kInk);
                    }
                } else {
                    words.text(fittedTrackName.c_str(), textX, top + 6.0f, g.heads, theme::kInk);
                }

                // The track's colour, as a stripe down the left edge (grey when it has none).
                {
                    const std::uint8_t col = mixer->trackAt(i).colour;
                    const ColorRgb stripe = (col > 0 && col < kTrackColourCount) ? kTrackColours[col] : theme::kGrid;
                    paint.fill(RectPx{g.heads.x + 1.0f, top + 1.0f, 5.0f, laneH - 1.0f}, g.heads, stripe);
                }

                drawFoldArrow(paint, foldArrowRect(g.heads.x, top), g.heads, mixer->trackAt(i).collapsed, theme::kInk);
                if (mixer->trackAt(i).collapsed) continue;   // a folded header: name and arrow only

                // Bottom row: [rec] [M] [S] + stacked L/R meter.
                const RectPx recRect  = headButtonRect(g.heads.x, top, laneH, 0);
                const RectPx muteRect = headButtonRect(g.heads.x, top, laneH, 1);
                const RectPx soloRect = headButtonRect(g.heads.x, top, laneH, 2);
                const float rowY = recRect.y;
                float bx = recRect.x;
                drawRecordDot(paint, icons, recRect, g.heads, mixer->trackAt(i).recArm);
                bx += kBtnS + kBtnGap;
                const bool muted = (i < snapshot.tracks.size()) && snapshot.tracks[i].muted;
                const bool solo  = (i < snapshot.tracks.size()) && snapshot.tracks[i].solo;
                drawHeaderButton(paint, words, muteRect, g.heads, "M", muted);
                bx += kBtnS + kBtnGap;
                drawHeaderButton(paint, words, soloRect, g.heads, "S", solo);
                bx += kBtnS + kBtnGap;
                drawHeaderButton(paint, words, headButtonRect(g.heads.x, top, laneH, 3), g.heads, "A", mixer->trackAt(i).automationOpen);
                bx += kBtnS + 8.0f;

                const float meterW = g.heads.x + kHeadW - kHeadPadRight - bx;
                if (meterW >= 16.0f) {
                    const float my = rowY + std::floor((kBtnS - (2.0f * kMeterBarH + kMeterGap)) * 0.5f);
                    const float pl = (i < snapshot.tracks.size()) ? snapshot.tracks[i].peakLeft : 0.0f;
                    const float pr = (i < snapshot.tracks.size()) ? snapshot.tracks[i].peakRight : 0.0f;
                    drawHeaderBar(paint, RectPx{bx, my, meterW, kMeterBarH}, pl, g.heads);
                    drawHeaderBar(paint, RectPx{bx, my + kMeterBarH + kMeterGap, meterW, kMeterBarH}, pr, g.heads);
                }
            }

            // 5a / 5b for one pane (`hv` its names column, `hOriginY` where its owners' stack would start on screen):
            // the return buses' and the master's rows, then the names of the automation lanes of owners `from` .. `to`.
            const auto drawHeadOwners = [&](const RectPx& hv, float hOriginY, std::size_t from, std::size_t to) {
            // 5a. The return buses: a thin row under the tracks with the bus name and the "A" button
            for (std::size_t i = std::max(from, tracks); i < to; ++i) {
                const float top = hOriginY + laneOffset(mixer, i);
                if (top + kBusRowH < hv.y || top > hv.y + hv.h) continue;
                paint.fill(RectPx{hv.x + 1.0f, top, kHeadW - 1.0f, kBusRowH}, hv, theme::kGrid);
                fillHairlineH(paint, hv.x, top + kBusRowH - 1.0f, kHeadW, hv, theme::kSoft);
                const std::string name = mixer->returnBusAt(busSlotOf(*mixer, i)).isMaster ? std::string("Master") : mixer->busName(i - tracks);
                const std::string fitted = fitTextCached(smallFont, name, kHeadW - kHeadPadLeftC - 8.0f - 18.0f - 6.0f, EllipsisMode::End);
                smallWords.text(fitted.c_str(), hv.x + kHeadPadLeftC, top + 7.0f, hv, theme::kInk);
                drawHeaderButton(paint, smallWords, busAutoButtonRect(hv.x, top), hv, "A", mixer->returnBusAt(busSlotOf(*mixer, i)).automationOpen);
            }

            // 5b. Automation lanes: a name for each row, under the track's (or bus's) header
            for (std::size_t i = from; i < to; ++i) {
                const float ah = autoHeight(mixer, i);
                if (ah <= 0.0f) continue;
                const float aTop = hOriginY + laneOffset(mixer, i) + laneHeight(mixer, i);
                if (aTop + ah < hv.y || aTop > hv.y + hv.h) continue;
                const auto& lanes = rigAt(*mixer, i).entries();
                paint.fill(RectPx{hv.x + 1.0f, aTop, kHeadW - 1.0f, ah}, hv, theme::kPaper);
                fillHairlineH(paint, hv.x, aTop, kHeadW, hv, theme::kSoft);   // between the track's header and its automation
                const float textX = hv.x + kHeadPadLeftC;
                const float textW = kHeadW - kHeadPadLeftC - 8.0f - 36.0f;   // (room for the "R" and the "x")
                drawHeaderButton(paint, smallWords, autoAddRect(hv.x, aTop + static_cast<float>(lanes.size()) * kAutoRowH), hv, "+ lane", false);
                fillHairlineH(paint, hv.x, aTop + ah - 1.0f, kHeadW, hv, theme::kSoft);
                for (std::size_t j = 0; j < lanes.size(); ++j) {
                    const float rowTop = aTop + static_cast<float>(j) * kAutoRowH;
                    if (rowTop + kAutoRowH < hv.y || rowTop > hv.y + hv.h) continue;
                    const AutomationTargetInfo info = infoAt(*mixer, i, lanes[j].target);
                    const std::string raw = lanes[j].lane.targetParam();
                    const std::string label = info.valid ? info.label : raw + " (unavailable)";
                    const std::string fitted = fitTextCached(smallFont, label, textW, EllipsisMode::End);
                    smallWords.text(fitted.c_str(), textX, rowTop + 5.0f, hv, info.valid ? theme::kInk : theme::kSoft);
                    if (info.valid) {   // the range, so the curve can be read
                        char hi[24], lo[24];
                        std::snprintf(hi, sizeof hi, "%g", static_cast<double>(info.maxValue));
                        std::snprintf(lo, sizeof lo, "%g", static_cast<double>(info.minValue));
                        smallWords.text(hi, textX, rowTop + 19.0f, hv, theme::kSoft);
                        smallWords.text(lo, textX, rowTop + kAutoRowH - 18.0f, hv, theme::kSoft);
                    }
                    drawHeaderButton(paint, smallWords, autoRemoveRect(hv.x, rowTop), hv, "x", false);
                    {   // "R" / "T": armed lanes record the knob's moves while playing
                        const RectPx ar = autoArmRect(hv.x, rowTop);
                        const bool armed = lanes[j].lane.armed();
                        paint.fill(ar, hv, armed ? theme::kLoud : theme::kPaper);
                        paint.outline(ar, hv, theme::kInk);
                        const AutomationRecordMode rm = lanes[j].lane.recordMode();
                        smallWords.centred(rm == AutomationRecordMode::Touch ? "T" : rm == AutomationRecordMode::Write ? "W" : "R", ar, hv,
                                           armed ? theme::kPaper : theme::kInk);
                    }
                    fillHairlineH(paint, hv.x, rowTop + kAutoRowH - 1.0f, kHeadW, hv, theme::kSoft);
                }
            }
            };
            drawHeadOwners(g.heads, g.heads.y - scrollY, 0, tracks);
            if (g.busHeads.h > 0.0f) drawHeadOwners(g.busHeads, g.busHeads.y - scrollYb - g.busBase, tracks, owners);

            // 6. Line between the names and the lanes
            fillHairlineV(paint, bounds.x + kHeadW, bounds.y + kTitleH, bounds.h - kTitleH, bounds, theme::kInk);   // (not through the title row)

            // 6b. The "+ lane" list
            if (state.autoPickTrack >= 0 && mixer != nullptr && static_cast<std::size_t>(state.autoPickTrack) < owners) {
                std::vector<AutoCandidate> cands = autoCandidates(*mixer, static_cast<std::size_t>(state.autoPickTrack));
                const bool nothingToAdd = cands.empty();
                filterCandidates(cands, state.autoPickFilter);
                const int visible = autoPickVisible(cands.size());
                const RectPx panel = autoPickPanel(state, bounds, visible);
                {
                    paint.fill(RectPx{panel.x + 3.0f, panel.y + 3.0f, panel.w, panel.h}, bounds, theme::kSoft);   // offset shadow
                    paint.fill(panel, bounds, theme::kPaper);
                    // The search row: what is typed (and a caret), or a hint.
                    const RectPx sr{panel.x, panel.y, panel.w, kAutoPickRowH};
                    if (state.autoPickFilter.empty()) {
                        smallWords.text("type to search", sr.x + 8.0f, sr.y + 4.0f, bounds, theme::kSoft);
                    } else {
                        const std::string shown = fitTextCached(smallFont, state.autoPickFilter + "_", panel.w - 16.0f, EllipsisMode::End);
                        smallWords.text(shown.c_str(), sr.x + 8.0f, sr.y + 4.0f, bounds, theme::kInk);
                    }
                    paint.fill(RectPx{sr.x, sr.y + sr.h - 1.0f, sr.w, 1.0f}, bounds, theme::kGrid);
                    if (cands.empty()) smallWords.text(nothingToAdd ? "(nothing left to add)" : "(no match)", sr.x + 8.0f, sr.y + kAutoPickRowH + 4.0f, bounds, theme::kSoft);
                    for (int r = 0; r < visible; ++r) {
                        const int ci = r + state.autoPickScroll;
                        if (ci < 0 || static_cast<std::size_t>(ci) >= cands.size()) break;
                        const RectPx rr{panel.x, panel.y + static_cast<float>(r + 1) * kAutoPickRowH, panel.w, kAutoPickRowH};
                        if (ci == state.autoPickHot) paint.fill(rr, bounds, theme::kGrid);
                        const std::string fitted = fitTextCached(smallFont, cands[static_cast<std::size_t>(ci)].label, panel.w - 20.0f, EllipsisMode::End);
                        smallWords.text(fitted.c_str(), rr.x + 8.0f, rr.y + 4.0f, bounds, theme::kInk);
                    }
                    if (static_cast<int>(cands.size()) > visible) {   // a thin bar: there is more, use the wheel
                        const float frac = static_cast<float>(visible) / static_cast<float>(cands.size());
                        const float start = static_cast<float>(state.autoPickScroll) / static_cast<float>(cands.size());
                        const float listH = panel.h - kAutoPickRowH;
                        paint.fill(RectPx{panel.x + panel.w - 4.0f, panel.y + kAutoPickRowH + listH * start, 3.0f, listH * frac}, bounds, theme::kSoft);
                    }
                    paint.outline(panel, bounds, theme::kInk);
                }
            }

            // 7. The snap list, on top of everything
            if (state.snapOpen) {
                const TitleBar tb = titleBar(bounds);
                if (tb.snapButton.w > 0.0f) {
                    const RectPx first = tb.snapList[0];
                    const RectPx last = tb.snapList[kSnapChoices - 1];
                    const RectPx panel{first.x, first.y, first.w, last.y + last.h - first.y};
                    paint.fill(RectPx{panel.x + 3.0f, panel.y + 3.0f, panel.w, panel.h}, bounds, theme::kSoft);   // offset shadow
                    paint.fill(panel, bounds, theme::kPaper);
                    for (int i = 0; i < kSnapChoices; ++i) {
                        const bool current = (i == state.snapIndex);
                        const bool hot = (i == state.snapHot);
                        if (current) paint.fill(tb.snapList[i], bounds, theme::kInk);
                        else if (hot) paint.fill(tb.snapList[i], bounds, theme::kGrid);
                        smallWords.centred(snapName(i), tb.snapList[i], bounds, current ? theme::kPaper : theme::kInk);
                    }
                    paint.outline(panel, bounds, theme::kInk);
                }
            }
        }
    );
}

RectPx TimelineWidget::addButtonRect(RectPx bounds) noexcept {
    if (bounds.w < kHeadW + 8.0f || bounds.h < kLanesTop + 8.0f) return RectPx{};
    // Two buttons share the cell: "+ Track" on the left, "- Track" on the right.
    const float half = (kHeadW - 12.0f - kButtonGap) * 0.5f;
    return RectPx{bounds.x + 6.0f, bounds.y + kTitleH + kMarkerH + 3.0f, half, kRulerH - 6.0f};   // level with the ruler
}

RectPx TimelineWidget::removeButtonRect(RectPx bounds) noexcept {
    const RectPx add = addButtonRect(bounds);
    if (add.w <= 0.0f) return RectPx{};
    return RectPx{add.x + add.w + kButtonGap, add.y, add.w, add.h};
}

TimelineWidget::DropTarget TimelineWidget::dropTargetAt(const TimelineState& state, RectPx bounds,
                                                        std::size_t trackCount, const Mixer* mixer,
                                                        float x, float y) noexcept {
    DropTarget t;
    if (mixer == nullptr) return t;
    const std::size_t n = std::min(trackCount, mixer->trackCount());
    const Geo g = computeGeo(bounds, n, state.pxPerBeat, mixer, state.busPaneFrac);
    if (!pointInRect(g.lanes, x, y)) return t;
    const int row = laneAt(mixer, n, y - g.lanes.y + state.scrollY);
    if (row < 0) return t;
    const auto ti = static_cast<std::size_t>(row);
    if (isTrackRemoved(mixer, ti)) return t;
    t.valid = true;
    t.track = ti;
    t.midi = mixer->trackAt(ti).isMidi();
    t.beat = std::max(0.0, static_cast<double>((x - g.lanes.x + state.scrollX) / state.pxPerBeat));
    return t;
}

const char* TimelineWidget::snapName(int index) noexcept {
    static constexpr const char* kNames[kSnapChoices] = {"OFF", "BAR", "1/4", "1/8", "1/16"};
    return kNames[std::clamp(index, 0, kSnapChoices - 1)];
}

double TimelineWidget::snapStepBeats(int index, double beatsPerBar) noexcept {
    switch (index) {
        case 0: return 0.0;
        case 1: return std::max(1.0, beatsPerBar);
        case 2: return 1.0;
        case 3: return 0.5;
        default: return 0.25;
    }
}

TimelineWidget::TitleBar TimelineWidget::titleBar(RectPx bounds) noexcept {
    TitleBar t;
    if (bounds.w < kHeadW + 8.0f || bounds.h < kLanesTop + 8.0f) return t;
    constexpr float kPad = 8.0f, kLabelW = 34.0f, kSnapW = 64.0f, kRowH = 20.0f, kGap = 12.0f, kFollowW = 62.0f, kLoopW = 68.0f, kReadoutW = 84.0f;
    const float y = bounds.y + 3.0f, h = kTitleH - 6.0f;
    const float right = bounds.x + bounds.w - kPad;   // nothing past here
    float x = bounds.x + kHeadW + kPad;
    if (x + kLabelW + kSnapW > right) return t;   // not even the snap fits
    t.snapLabel = RectPx{x, y, kLabelW, h};
    x += kLabelW;
    t.snapButton = RectPx{x, y, kSnapW, h};
    for (int i = 0; i < kSnapChoices; ++i) {
        t.snapList[i] = RectPx{x, y + h + 1.0f + static_cast<float>(i) * kRowH, kSnapW, kRowH};
    }
    x += kSnapW;
    x += kGap;
    if (x + kFollowW > right) return t;
    t.follow = RectPx{x, y, kFollowW, h};
    x += kFollowW + kGap;
    if (x + kLoopW > right) return t;
    t.loop = RectPx{x, y, kLoopW, h};
    x += kLoopW + kGap;
    if (x + kReadoutW > right) return t;
    t.readout = RectPx{x, y, kReadoutW, h};
    return t;
}

RectPx TimelineWidget::zoomSliderRect(RectPx bounds) noexcept {
    if (bounds.w < kHeadW + 8.0f || bounds.h < kLanesTop + 8.0f) return RectPx{};
    return RectPx{bounds.x + 6.0f, bounds.y + 2.0f, kHeadW - 12.0f, kTitleH - 4.0f};
}

RectPx TimelineWidget::cornerRect(RectPx bounds, std::size_t trackCount, float beatPx) noexcept {
    return computeGeo(bounds, trackCount, beatPx, nullptr).corner;   // the corner depends on the width only
}

} // namespace aura::ui

#include "ui/PianoRollWidget.hpp"
#include "ui/PaintKit.hpp"
#include "ui/SmoothScroll.hpp"

#include "MidiClip.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace aura::ui {
namespace {

using namespace paintkit;
using Drag = PianoRollState::Drag;

constexpr float kKeysW = PianoRollWidget::kKeysW;
constexpr float kRowH = PianoRollWidget::kRowH;
constexpr float kRulerH = PianoRollWidget::kRulerH;
constexpr float kSb = PianoRollWidget::kScrollbarSize;
constexpr int kMaxBeats = PianoRollWidget::kMaxBeats;
constexpr float kTotalH = 128.0f * kRowH;

constexpr ColorRgb kScrollTrack{0.98f, 0.98f, 0.98f};
constexpr ColorRgb kScrollGrab{0.75f, 0.75f, 0.75f};
constexpr ColorRgb kScrollGrabActive{0.49f, 0.49f, 0.49f};
constexpr ColorRgb kBlackRow{0.925f, 0.925f, 0.918f};
constexpr ColorRgb kSubLine{0.915f, 0.915f, 0.91f};
constexpr ColorRgb kOutsideClip{0.875f, 0.875f, 0.868f};   // grid outside the open clip

// ---- Geometry shared by update() and render() ----

struct Geo {
    RectPx inner{};
    RectPx ruler{};
    RectPx keys{};
    RectPx grid{};
    RectPx vel{};
    RectPx velKeys{};
    RectPx vbar{};
    RectPx hbar{};
    float totalW{0.0f};
    float maxScrollX{0.0f};
    float maxScrollY{0.0f};
};

Geo computeGeo(RectPx b, float pxPerBeat) noexcept {
    Geo g{};
    g.inner = RectPx{b.x + 1.0f, b.y + 1.0f, std::max(0.0f, b.w - 2.0f), std::max(0.0f, b.h - 2.0f)};

    const float gridW = std::max(0.0f, g.inner.w - kKeysW - kSb);
    const float velH = std::clamp(g.inner.h * 0.25f, 24.0f, 48.0f);
    const float gridH = std::max(0.0f, g.inner.h - kRulerH - velH - kSb);
    const float gx = g.inner.x + kKeysW;

    g.ruler = RectPx{gx, g.inner.y, gridW, kRulerH};
    g.keys = RectPx{g.inner.x, g.inner.y + kRulerH, kKeysW, gridH};
    g.grid = RectPx{gx, g.inner.y + kRulerH, gridW, gridH};
    g.vel = RectPx{gx, g.grid.y + gridH, gridW, velH};
    g.velKeys = RectPx{g.inner.x, g.grid.y + gridH, kKeysW, velH};
    g.vbar = RectPx{gx + gridW, g.grid.y, kSb, gridH};
    g.hbar = RectPx{gx, g.vel.y + velH, gridW, kSb};

    g.totalW = static_cast<float>(kMaxBeats) * pxPerBeat;
    g.maxScrollX = std::max(0.0f, g.totalW - gridW);
    g.maxScrollY = std::max(0.0f, kTotalH - gridH);
    return g;
}

struct Thumb {
    float start;
    float len;
};

Thumb thumbFor(float trackStart, float trackLen, float scroll, float maxScroll, float viewLen, float totalLen) noexcept {
    if (trackLen <= 0.0f) return Thumb{trackStart, 0.0f};
    if (maxScroll <= 0.0f || totalLen <= 0.0f) return Thumb{trackStart, trackLen};
    const float len = std::clamp(trackLen * viewLen / totalLen, std::min(12.0f, trackLen), trackLen);
    const float range = trackLen - len;
    return Thumb{trackStart + (scroll / maxScroll) * range, len};
}

void clampScroll(PianoRollState& s, const Geo& g) noexcept {
    s.scrollX = std::clamp(s.scrollX, 0.0f, g.maxScrollX);
    s.scrollY = std::clamp(s.scrollY, 0.0f, g.maxScrollY);
}

// ---- Coordinate helpers ----

double beatAtX(const PianoRollState& s, const Geo& g, float x) noexcept {
    return static_cast<double>(x - g.grid.x + s.scrollX) / static_cast<double>(s.pxPerBeat);
}
float xAtBeat(const PianoRollState& s, const Geo& g, double beat) noexcept {
    return g.grid.x + static_cast<float>(beat * static_cast<double>(s.pxPerBeat)) - s.scrollX;
}
int pitchAtY(const PianoRollState& s, const Geo& g, float y) noexcept {
    const int row = static_cast<int>(std::floor((y - g.grid.y + s.scrollY) / kRowH));
    return std::clamp(127 - row, 0, 127);
}
float rowTop(const PianoRollState& s, const Geo& g, int pitch) noexcept {
    return g.grid.y + static_cast<float>(127 - pitch) * kRowH - s.scrollY;
}

double snapRound(double beat, double step) noexcept { return std::round(beat / step) * step; }
double snapFloor(double beat, double step) noexcept { return std::floor(beat / step + 1e-9) * step; }

RectPx noteRect(const PianoRollState& s, const Geo& g, const MidiNote& n) noexcept {
    const float x0 = std::floor(xAtBeat(s, g, n.startBeat));
    const float x1 = std::floor(xAtBeat(s, g, n.startBeat + n.durationBeats));
    return RectPx{x0, rowTop(s, g, n.pitch) + 1.0f, std::max(3.0f, x1 - x0), kRowH - 2.0f};
}

int hitNote(const PianoRollState& s, const Geo& g, const MidiPattern& pattern, float mx, float my) noexcept {
    const auto& notes = pattern.notes();
    // Selected notes are drawn on top, so they win. Otherwise the last drawn wins.
    for (const bool wantSelected : {true, false}) {
        for (std::size_t i = notes.size(); i-- > 0;) {
            if (notes[i].selected == wantSelected && pointInRect(noteRect(s, g, notes[i]), mx, my)) {
                return static_cast<int>(i);
            }
        }
    }
    return PianoRollState::kNoNote;
}

// Velocity bar x position (centre) and the usable height of the lane.
constexpr float kVelPad = 2.0f;

std::uint8_t velocityFromY(const Geo& g, float y) noexcept {
    const float usable = std::max(1.0f, g.vel.h - 2.0f * kVelPad);
    const float t = ((g.vel.y + g.vel.h - kVelPad) - y) / usable;
    return static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(t * 127.0f)), 1, 127));
}

// Notes in a chord share a start beat, so their bars sit on top of each other. Among the bars under
// the mouse, pick the one whose top edge is closest to the click height (ties: selected, then last).
int hitVelocityBar(const PianoRollState& s, const Geo& g, const MidiPattern& pattern, float mx, float my) noexcept {
    const auto& notes = pattern.notes();
    const float usable = std::max(1.0f, g.vel.h - 2.0f * kVelPad);
    const float baseY = g.vel.y + g.vel.h - kVelPad;
    int best = PianoRollState::kNoNote;
    float bestDist = 1e9f;
    for (std::size_t i = 0; i < notes.size(); ++i) {
        if (std::fabs(mx - xAtBeat(s, g, notes[i].startBeat)) > 3.0f) continue;
        const float top = baseY - usable * static_cast<float>(notes[i].velocity) / 127.0f;
        const float dist = std::fabs(my - top) - (notes[i].selected ? 0.5f : 0.0f);
        if (dist <= bestDist) {   // <= so later (topmost) notes win ties
            bestDist = dist;
            best = static_cast<int>(i);
        }
    }
    return best;
}

void deselectAll(MidiPattern& pattern) noexcept {
    for (MidiNote& n : pattern.notesMutable()) n.selected = false;
}

void deleteSelected(PianoRollState& s, MidiPattern& pattern) noexcept {
    std::erase_if(pattern.notesMutable(), [](const MidiNote& n) { return n.selected; });
    // Note indices have shifted, so never leave a stale one behind.
    s.drag = Drag::None;
    s.dragNote = PianoRollState::kNoNote;
}

void copySelected(PianoRollState& s, const MidiPattern& pattern) {
    double first = static_cast<double>(kMaxBeats);
    double end = 0.0;
    for (const MidiNote& n : pattern.notes()) {
        if (!n.selected) continue;
        first = std::min(first, n.startBeat);
        end = std::max(end, n.startBeat + n.durationBeats);
    }
    if (end <= 0.0) return;   // nothing selected: keep the old clipboard

    s.clipboard.clear();
    for (const MidiNote& n : pattern.notes()) {
        if (!n.selected) continue;
        s.clipboard.push_back(n);
        s.clipboard.back().startBeat -= first;
    }
    s.clipboardEndBeat = end;
}

// Pasted notes keep their pitch and become the selection, so they can be dragged straight away.
void paste(PianoRollState& s, MidiPattern& pattern, double atBeat) {
    if (s.clipboard.empty()) return;
    deselectAll(pattern);
    auto& notes = pattern.notesMutable();
    for (MidiNote n : s.clipboard) {
        n.startBeat += atBeat;
        if (notes.size() >= kMaxSnapshotNotes) break;
        if (n.startBeat + n.durationBeats > static_cast<double>(kMaxBeats)) continue;
        n.selected = true;
        notes.push_back(n);
    }
}

// Moves, resizes or changes the velocity of every selected note by the same amount as the
// note under the mouse (the anchor). Always works from dragOrigin, so rounding cannot pile up.
void dragSelected(PianoRollState& s, const Geo& g, MidiPattern& pattern, const MouseInputState& m, double step) noexcept {
    auto& notes = pattern.notesMutable();
    if (s.dragNote < 0 || static_cast<std::size_t>(s.dragNote) >= notes.size() ||
        s.dragOrigin.size() != notes.size()) return;
    const MidiNote& anchor = s.dragOrigin[static_cast<std::size_t>(s.dragNote)];

    if (s.drag == Drag::Move) {
        // Limit the movement so that no selected note leaves the grid.
        double minStart = anchor.startBeat;
        double maxEnd = anchor.startBeat + anchor.durationBeats;
        int low = anchor.pitch;
        int high = anchor.pitch;
        for (const MidiNote& n : s.dragOrigin) {
            if (!n.selected) continue;
            minStart = std::min(minStart, n.startBeat);
            maxEnd = std::max(maxEnd, n.startBeat + n.durationBeats);
            low = std::min<int>(low, n.pitch);
            high = std::max<int>(high, n.pitch);
        }
        const double rawStart = beatAtX(s, g, m.x) - s.grabOffsetBeats;
        const double dBeat = std::clamp(snapRound(rawStart, step) - anchor.startBeat,
                                        -minStart, std::max(-minStart, static_cast<double>(kMaxBeats) - maxEnd));
        const int dPitch = std::clamp(pitchAtY(s, g, m.y) - anchor.pitch, -low, 127 - high);

        for (std::size_t i = 0; i < notes.size(); ++i) {
            if (!s.dragOrigin[i].selected) continue;
            notes[i].startBeat = s.dragOrigin[i].startBeat + dBeat;
            notes[i].pitch = static_cast<std::uint8_t>(s.dragOrigin[i].pitch + dPitch);
        }
    } else if (s.drag == Drag::Resize) {
        const double dDur = snapRound(beatAtX(s, g, m.x), step) - (anchor.startBeat + anchor.durationBeats);
        for (std::size_t i = 0; i < notes.size(); ++i) {
            const MidiNote& o = s.dragOrigin[i];
            if (!o.selected) continue;
            const double maxDur = std::max(step, static_cast<double>(kMaxBeats) - o.startBeat);
            notes[i].durationBeats = std::clamp(o.durationBeats + dDur, step, maxDur);
        }
    } else if (s.drag == Drag::Velocity) {
        const int delta = velocityFromY(g, m.y) - anchor.velocity;
        for (std::size_t i = 0; i < notes.size(); ++i) {
            if (!s.dragOrigin[i].selected) continue;
            notes[i].velocity = static_cast<std::uint8_t>(std::clamp(s.dragOrigin[i].velocity + delta, 1, 127));
        }
        s.lastVelocity = notes[static_cast<std::size_t>(s.dragNote)].velocity;
    }
}

// Everything already selected before the drag stays selected, plus whatever the box touches.
void boxSelect(PianoRollState& s, const Geo& g, MidiPattern& pattern, const MouseInputState& m) noexcept {
    s.boxX1 = m.x - g.grid.x + s.scrollX;
    s.boxY1 = m.y - g.grid.y + s.scrollY;
    const float left = std::min(s.boxX0, s.boxX1) + g.grid.x - s.scrollX;
    const float right = std::max(s.boxX0, s.boxX1) + g.grid.x - s.scrollX;
    const float top = std::min(s.boxY0, s.boxY1) + g.grid.y - s.scrollY;
    const float bottom = std::max(s.boxY0, s.boxY1) + g.grid.y - s.scrollY;

    auto& notes = pattern.notesMutable();
    if (s.dragOrigin.size() != notes.size()) return;
    for (std::size_t i = 0; i < notes.size(); ++i) {
        const RectPx r = noteRect(s, g, notes[i]);
        const bool touched = r.x < right && r.x + r.w > left && r.y < bottom && r.y + r.h > top;
        notes[i].selected = s.dragOrigin[i].selected || touched;
    }
}

ColorRgb lerp(ColorRgb a, ColorRgb b, float t) noexcept {
    return ColorRgb{a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}

bool isBlackKey(int pitch) noexcept {
    switch (pitch % 12) {
        case 1: case 3: case 6: case 8: case 10: return true;
        default: return false;
    }
}

} // namespace

// =====================================================================================
// focusOnClip
// =====================================================================================

void PianoRollWidget::focusOnClip(
    PianoRollState& s,
    RectPx bounds,
    const MidiPattern& pattern,
    const MidiClipInstance& clip
) noexcept {
    s.pxPerBeat = std::clamp(s.pxPerBeat, kMinPxPerBeat, kMaxPxPerBeat);
    const Geo g = computeGeo(bounds, s.pxPerBeat);

    // Pitch range of the notes this clip plays (the part of the pattern from offsetBeats on).
    // If it plays none, use every note in the pattern instead.
    const double winStart = clip.offsetBeats;
    const double winEnd = clip.offsetBeats + clip.lengthBeats;
    int lo = 128;
    int hi = -1;
    for (const MidiNote& n : pattern.notes()) {
        if (n.startBeat < winEnd && n.startBeat + n.durationBeats > winStart) {
            lo = std::min<int>(lo, n.pitch);
            hi = std::max<int>(hi, n.pitch);
        }
    }
    if (hi < 0) {
        for (const MidiNote& n : pattern.notes()) {
            lo = std::min<int>(lo, n.pitch);
            hi = std::max<int>(hi, n.pitch);
        }
    }

    float y = PianoRollState{}.scrollY;   // no notes: the usual start, around C5
    if (hi >= 0) {
        const float top = static_cast<float>(127 - hi) * kRowH;
        const float bottom = static_cast<float>(127 - lo + 1) * kRowH;
        y = (bottom - top >= g.grid.h)
          ? top - kRowH                              // taller than the view: start at the highest note
          : (top + bottom) * 0.5f - g.grid.h * 0.5f; // otherwise centre them
    }
    const float x = static_cast<float>(winStart * static_cast<double>(s.pxPerBeat));

    s.scrollX = std::clamp(x, 0.0f, g.maxScrollX);
    s.scrollY = std::clamp(y, 0.0f, g.maxScrollY);
    s.targetScrollX = s.scrollX;
    s.targetScrollY = s.scrollY;
}

// =====================================================================================
// update
// =====================================================================================

void PianoRollWidget::update(
    PianoRollState& s,
    const MouseInputState& m,
    float dtSec,
    RectPx bounds,
    MidiPattern& pattern
) noexcept {
    s.pxPerBeat = std::clamp(s.pxPerBeat, kMinPxPerBeat, kMaxPxPerBeat);
    if (s.snapIndex > 2) s.snapIndex = 1;
    Geo g = computeGeo(bounds, s.pxPerBeat);
    clampScroll(s, g);

    if (s.dragNote >= static_cast<int>(pattern.notes().size())) {
        s.drag = Drag::None;
        s.dragNote = PianoRollState::kNoNote;
    }

    const double step = s.snapStep();
    const bool overRoll = pointInRect(RectPx{g.inner.x, g.inner.y, g.inner.w, g.inner.h}, m.x, m.y);

    // ---- Wheel: scroll, or zoom with ctrl ----
    if (overRoll && (m.wheelX != 0.0f || m.wheelY != 0.0f)) {
        if (m.ctrlHeld && m.wheelY != 0.0f) {
            const float anchorX = std::clamp(m.x, g.grid.x, g.grid.x + g.grid.w);
            const double anchorBeat = beatAtX(s, g, anchorX);
            s.pxPerBeat = std::clamp(s.pxPerBeat * std::pow(1.15f, m.wheelY), kMinPxPerBeat, kMaxPxPerBeat);
            g = computeGeo(bounds, s.pxPerBeat);
            s.scrollX = static_cast<float>(anchorBeat * static_cast<double>(s.pxPerBeat)) - (anchorX - g.grid.x);
            clampScroll(s, g);
            s.targetScrollX = s.scrollX;   // zoom is instant, so the beat under the mouse stays put
        } else {
            s.targetScrollY -= m.wheelY * scrollStep(kRowH * 3.0f, g.grid.h);
            s.targetScrollX += m.wheelX * scrollStep(40.0f, g.grid.w);
        }
    }

    // Glide before the clicks below, so they hit what is about to be drawn.
    s.targetScrollX = std::clamp(s.targetScrollX, 0.0f, g.maxScrollX);
    s.targetScrollY = std::clamp(s.targetScrollY, 0.0f, g.maxScrollY);
    glideTo(s.scrollX, s.targetScrollX, dtSec);
    glideTo(s.scrollY, s.targetScrollY, dtSec);

    // ---- Keyboard ----
    if (s.drag == Drag::None) {
        if (m.selectAllPressed) {
            for (MidiNote& n : pattern.notesMutable()) n.selected = true;
        }
        if (m.deselectPressed) deselectAll(pattern);
        if (m.copyPressed || m.cutPressed) copySelected(s, pattern);
        if (m.cutPressed || m.deletePressed) deleteSelected(s, pattern);
        if (m.pastePressed) {
            // Paste at the mouse if it is over the grid, otherwise right after the copied notes.
            const double at = pointInRect(g.grid, m.x, m.y)
                ? snapFloor(beatAtX(s, g, m.x), step)
                : s.clipboardEndBeat;
            paste(s, pattern, at);
        }
    }

    // ---- Right click: delete the note under the mouse (or the whole selection if it is in it);
    //      on empty grid, ask for the roll menu ----
    if (m.rightPressed && s.drag == Drag::None && pointInRect(g.grid, m.x, m.y)) {
        const int hit = hitNote(s, g, pattern, m.x, m.y);
        if (hit != PianoRollState::kNoNote) {
            auto& notes = pattern.notesMutable();
            if (!notes[static_cast<std::size_t>(hit)].selected) {
                deselectAll(pattern);
                notes[static_cast<std::size_t>(hit)].selected = true;
            }
            deleteSelected(s, pattern);
        } else {
            s.menuRequest = true;   // empty grid: the roll menu
            s.menuX = m.x;
            s.menuY = m.y;
        }
    }

    // ---- Left press: decide what starts ----
    if (m.leftPressed && s.drag == Drag::None) {
        const Thumb ht = thumbFor(g.hbar.x, g.hbar.w, s.scrollX, g.maxScrollX, g.grid.w, g.totalW);
        const Thumb vt = thumbFor(g.vbar.y, g.vbar.h, s.scrollY, g.maxScrollY, g.grid.h, kTotalH);

        if (pointInRect(g.hbar, m.x, m.y) && g.maxScrollX > 0.0f) {
            s.drag = Drag::HScroll;
            const bool onThumb = m.x >= ht.start && m.x <= ht.start + ht.len;
            s.grabOffsetPx = onThumb ? m.x - ht.start : ht.len * 0.5f;
        } else if (pointInRect(g.vbar, m.x, m.y) && g.maxScrollY > 0.0f) {
            s.drag = Drag::VScroll;
            const bool onThumb = m.y >= vt.start && m.y <= vt.start + vt.len;
            s.grabOffsetPx = onThumb ? m.y - vt.start : vt.len * 0.5f;
        } else if (pointInRect(g.grid, m.x, m.y)) {
            const int hit = hitNote(s, g, pattern, m.x, m.y);
            const double mouseBeat = beatAtX(s, g, m.x);
            auto& notes = pattern.notesMutable();
            if (hit != PianoRollState::kNoNote) {
                MidiNote& n = notes[static_cast<std::size_t>(hit)];
                if (m.ctrlHeld) {
                    n.selected = !n.selected;   // Ctrl+click: add to or remove from the selection
                } else {
                    // Clicking a selected note keeps the group, so it can be dragged together.
                    if (!n.selected) { deselectAll(pattern); n.selected = true; }
                    const RectPx r = noteRect(s, g, n);
                    const float handle = std::min(7.0f, r.w * 0.4f);
                    s.dragNote = hit;
                    s.lastVelocity = n.velocity;
                    if (m.x >= r.x + r.w - handle) {
                        s.drag = Drag::Resize;
                    } else {
                        s.drag = Drag::Move;
                        s.grabOffsetBeats = mouseBeat - n.startBeat;
                    }
                    s.dragOrigin = notes;
                }
            } else if (m.ctrlHeld) {   // Ctrl+drag on empty grid: box selection
                s.drag = Drag::Box;
                s.boxX0 = s.boxX1 = m.x - g.grid.x + s.scrollX;
                s.boxY0 = s.boxY1 = m.y - g.grid.y + s.scrollY;
                s.dragOrigin = notes;
            } else if (notes.size() < kMaxSnapshotNotes) {
                MidiNote n{};
                n.pitch = static_cast<std::uint8_t>(pitchAtY(s, g, m.y));
                n.velocity = std::clamp<std::uint8_t>(s.lastVelocity, 1, 127);
                n.channel = 0;
                n.startBeat = std::clamp(snapFloor(mouseBeat, step), 0.0, static_cast<double>(kMaxBeats) - step);
                n.durationBeats = step;
                n.selected = true;
                deselectAll(pattern);
                notes.push_back(n);
                s.dragNote = static_cast<int>(notes.size()) - 1;
                s.drag = Drag::Resize;
                s.dragOrigin = notes;
            }
        } else if (pointInRect(g.vel, m.x, m.y)) {
            const int hit = hitVelocityBar(s, g, pattern, m.x, m.y);
            if (hit != PianoRollState::kNoNote) {
                auto& notes = pattern.notesMutable();
                MidiNote& n = notes[static_cast<std::size_t>(hit)];
                if (!n.selected) { deselectAll(pattern); n.selected = true; }
                s.dragNote = hit;
                s.drag = Drag::Velocity;
                s.dragOrigin = notes;
            } else {
                deselectAll(pattern);   // click on empty lane space deselects
            }
        } else if (pointInRect(g.ruler, m.x, m.y) || pointInRect(g.keys, m.x, m.y)) {
            deselectAll(pattern);       // click on ruler / keys deselects
        }
    }

    // ---- Active drag ----
    if (s.drag != Drag::None) {
        if (!m.leftDown && !m.leftReleased && !m.leftPressed) {
            // The button went up without us seeing it (focus loss etc).
            s.drag = Drag::None;
            s.dragNote = PianoRollState::kNoNote;
        } else {
            if (s.drag == Drag::Move || s.drag == Drag::Resize || s.drag == Drag::Velocity) {
                dragSelected(s, g, pattern, m, step);
            } else if (s.drag == Drag::Box) {
                boxSelect(s, g, pattern, m);
            } else if (s.drag == Drag::HScroll) {
                const Thumb t = thumbFor(g.hbar.x, g.hbar.w, s.scrollX, g.maxScrollX, g.grid.w, g.totalW);
                const float range = g.hbar.w - t.len;
                if (range > 0.0f) {
                    s.scrollX = (m.x - s.grabOffsetPx - g.hbar.x) / range * g.maxScrollX;
                    clampScroll(s, g);
                    s.targetScrollX = s.scrollX;
                }
            } else if (s.drag == Drag::VScroll) {
                const Thumb t = thumbFor(g.vbar.y, g.vbar.h, s.scrollY, g.maxScrollY, g.grid.h, kTotalH);
                const float range = g.vbar.h - t.len;
                if (range > 0.0f) {
                    s.scrollY = (m.y - s.grabOffsetPx - g.vbar.y) / range * g.maxScrollY;
                    clampScroll(s, g);
                    s.targetScrollY = s.scrollY;
                }
            }

            // A quick click has press and release in the same frame (leftDown already false).
            if (m.leftReleased || !m.leftDown) {
                s.drag = Drag::None;
                s.dragNote = PianoRollState::kNoNote;
            }
        }
    }
}

void PianoRollWidget::renderEmpty(
    QuadBatch& batch,
    const FontAtlas& font,
    std::vector<GlyphQuadPx>& glyphScratch,
    RectPx bounds,
    int viewportW,
    int viewportH,
    ScissorGuard::GlEnableFn glEnableFn,
    ScissorGuard::GlDisableFn glDisableFn,
    ScissorGuard::GlScissorFn glScissorFn
) const noexcept {
    if (viewportW <= 0 || viewportH <= 0 || bounds.w <= 4.0f || bounds.h <= 4.0f) return;

    drawClippedRegion(
        batch, bounds, viewportW, viewportH, glEnableFn, glDisableFn, glScissorFn,
        [&](QuadBatch& b) noexcept {
            const Painter paint{b, viewportW, viewportH};
            const TextPainter words{paint, font, glyphScratch};
            paint.fill(bounds, bounds, theme::kPaper);
            words.centred("No clip open. Double-click a MIDI clip (or an empty MIDI lane) to edit.",
            bounds, bounds, theme::kSoft);
        }
    );
}

// =====================================================================================
// render
// =====================================================================================

void PianoRollWidget::render(
    QuadBatch& batch,
    const PianoRollState& s,
    const MidiPattern& pattern,
    double playheadBeats,
    double clipStartBeat,
    double clipEndBeat,
    int beatsPerBar,
    const FontAtlas& font,
    std::vector<GlyphQuadPx>& glyphScratch,
    RectPx bounds,
    int viewportW,
    int viewportH,
    ScissorGuard::GlEnableFn glEnableFn,
    ScissorGuard::GlDisableFn glDisableFn,
    ScissorGuard::GlScissorFn glScissorFn
) const noexcept {
    if (viewportW <= 0 || viewportH <= 0 || bounds.w <= 4.0f || bounds.h <= 4.0f) return;

    drawClippedRegion(
        batch, bounds, viewportW, viewportH, glEnableFn, glDisableFn, glScissorFn,
        [&](QuadBatch& b) noexcept {
            const Painter paint{b, viewportW, viewportH};
            const TextPainter words{paint, font, glyphScratch};

            const float ppb = std::clamp(s.pxPerBeat, kMinPxPerBeat, kMaxPxPerBeat);
            const Geo g = computeGeo(bounds, ppb);
            PianoRollState view = s;   // clamped copy, render never mutates
            view.pxPerBeat = ppb;
            clampScroll(view, g);

            const int bpb = std::max(1, beatsPerBar);
            const double step = view.snapStep();

            paint.fill(bounds, bounds, theme::kPaper);

            // ---- Grid: pitch rows ----
            {
                const RectPx clip2 = g.grid;
                const int firstRow = static_cast<int>(std::floor(view.scrollY / kRowH));
                const int lastRow = static_cast<int>(std::ceil((view.scrollY + g.grid.h) / kRowH));
                for (int row = std::max(0, firstRow); row <= std::min(127, lastRow); ++row) {
                    const int pitch = 127 - row;
                    const float y = g.grid.y + static_cast<float>(row) * kRowH - view.scrollY;
                    if (isBlackKey(pitch)) paint.fill(RectPx{g.grid.x, y, g.grid.w, kRowH}, clip2, kBlackRow);
                    if (pitch % 12 == 0) paint.hLine(g.grid.x, y + kRowH - 1.0f, g.grid.w, clip2, theme::kGrid);
                }

                // The part of the pattern the open clip does not play, shaded (grid lines go on top).
                const float clipX0 = xAtBeat(view, g, clipStartBeat);
                const float clipX1 = xAtBeat(view, g, clipEndBeat);
                const auto shadeOutside = [&](float top, float height, const RectPx& clipRect) {
                    const float left = g.grid.x;
                    const float right = g.grid.x + g.grid.w;
                    if (clipX0 > left) paint.fill(RectPx{left, top, std::min(clipX0, right) - left, height}, clipRect, kOutsideClip);
                    if (clipX1 < right) paint.fill(RectPx{std::max(clipX1, left), top, right - std::max(clipX1, left), height}, clipRect, kOutsideClip);
                };
                shadeOutside(g.grid.y, g.grid.h, clip2);
                shadeOutside(g.vel.y, g.vel.h, g.vel);

                // Vertical lines. If the snap step is too tight for the zoom, use a coarser line step.
                double lineStep = step;
                while (lineStep * static_cast<double>(ppb) < 6.0) lineStep *= 2.0;
                const long firstLine = static_cast<long>(std::floor(view.scrollX / (lineStep * ppb)));
                for (long i = std::max(0L, firstLine);; ++i) {
                    const double beat = static_cast<double>(i) * lineStep;
                    if (beat > static_cast<double>(kMaxBeats)) break;
                    const float x = std::floor(xAtBeat(view, g, beat));
                    if (x >= g.grid.x + g.grid.w) break;
                    const bool isBar = std::fmod(beat, static_cast<double>(bpb)) < 1e-6;
                    const bool isBeat = std::fmod(beat, 1.0) < 1e-6;
                    paint.vLine(x, g.grid.y, g.grid.h, clip2, isBar ? theme::kSoft : (isBeat ? theme::kGrid : kSubLine));
                    // Same lines in the velocity lane so bars line up with the grid.
                    paint.vLine(x, g.vel.y, g.vel.h, g.vel, isBar ? theme::kGrid : kSubLine);
                }

                // ---- Notes (selected one last so it sits on top) ----
                const auto& notes = pattern.notes();
                auto drawNote = [&](std::size_t i, bool selected) {
                    const MidiNote& n = notes[i];
                    const RectPx r = noteRect(view, g, n);
                    const float t = static_cast<float>(n.velocity - 1) / 126.0f;
                    // A note wholly outside the open clip is never played: draw it faded.
                    const bool silent = n.startBeat >= clipEndBeat || n.startBeat + n.durationBeats <= clipStartBeat;
                    const ColorRgb fill = selected ? theme::kLoud : lerp(theme::kSoft, theme::kInk, t);
                    paint.fill(r, clip2, silent ? lerp(fill, kOutsideClip, 0.6f) : fill);
                    paint.outline(r, clip2, silent ? theme::kSoft : theme::kInk);
                };
                for (const bool selectedPass : {false, true}) {   // selected ones last, on top
                    for (std::size_t i = 0; i < notes.size(); ++i) {
                        if (notes[i].selected == selectedPass) drawNote(i, selectedPass);
                    }
                }
                if (view.drag == Drag::Box) {
                    const RectPx box{
                        g.grid.x + std::min(view.boxX0, view.boxX1) - view.scrollX,
                        g.grid.y + std::min(view.boxY0, view.boxY1) - view.scrollY,
                        std::fabs(view.boxX1 - view.boxX0),
                        std::fabs(view.boxY1 - view.boxY0)};
                    paint.outline(box, clip2, theme::kInk);
                }

                // ---- Where the open clip starts and ends ----
                for (const float x : {std::floor(clipX0), std::floor(clipX1)}) {
                    paint.vLine(x, g.grid.y, g.grid.h, clip2, theme::kInk);
                    paint.vLine(x, g.vel.y, g.vel.h, g.vel, theme::kInk);
                    paint.vLine(x, g.ruler.y, g.ruler.h, g.ruler, theme::kInk);
                }

                // ---- Playhead ----
                const float px = std::floor(xAtBeat(view, g, playheadBeats));
                paint.vLine(px, g.grid.y, g.grid.h, clip2, theme::kLoud);
                paint.vLine(px, g.ruler.y, g.ruler.h, g.ruler, theme::kLoud);
            }

            // ---- Ruler ----
            {
                paint.fill(g.ruler, g.ruler, theme::kPaper);
                const long firstBeat = static_cast<long>(std::floor(view.scrollX / ppb));
                for (long beat = std::max(0L, firstBeat); beat <= kMaxBeats; ++beat) {
                    const float x = std::floor(xAtBeat(view, g, static_cast<double>(beat)));
                    if (x >= g.ruler.x + g.ruler.w) break;
                    const bool isBar = (beat % bpb) == 0;
                    if (isBar) {
                        paint.vLine(x, g.ruler.y, g.ruler.h, g.ruler, theme::kSoft);
                        char label[24];
                        std::snprintf(label, sizeof(label), "%ld", beat / bpb + 1);
                        words.text(label, x + 3.0f, g.ruler.y + 2.0f, g.ruler, theme::kInk);
                    } else if (ppb >= 8.0f) {
                        paint.vLine(x, g.ruler.y + g.ruler.h - 5.0f, 4.0f, g.ruler, theme::kSoft);
                    }
                }
                const float px = std::floor(xAtBeat(view, g, playheadBeats));
                paint.vLine(px, g.ruler.y, g.ruler.h, g.ruler, theme::kLoud);
            }

            // ---- Keys ----
            {
                paint.fill(g.keys, g.keys, theme::kPaper);
                const int firstRow = static_cast<int>(std::floor(view.scrollY / kRowH));
                const int lastRow = static_cast<int>(std::ceil((view.scrollY + g.grid.h) / kRowH));
                const float lineH = font.ascent() - font.descent();
                for (int row = std::max(0, firstRow); row <= std::min(127, lastRow); ++row) {
                    const int pitch = 127 - row;
                    const float y = g.keys.y + static_cast<float>(row) * kRowH - view.scrollY;
                    paint.hLine(g.keys.x, y + kRowH - 1.0f, g.keys.w, g.keys, theme::kGrid);
                    if (isBlackKey(pitch)) {
                        paint.fill(RectPx{g.keys.x, y + 1.0f, std::floor(kKeysW * 0.62f), kRowH - 2.0f}, g.keys, theme::kInk);
                    } else if (pitch % 12 == 0) {
                        char label[16];
                        std::snprintf(label, sizeof(label), "C%d", pitch / 12 - 1);
                        words.text(label, g.keys.x + kKeysW - 4.0f - font.measureTextWidth(label),
                                   std::floor(y + (kRowH - lineH) / 2.0f), g.keys, theme::kInk);
                    }
                }
            }

            // ---- Velocity lane ----
            {
                paint.fill(g.vel, g.vel, theme::kPaper);
                // redraw the grid lines under the bars (they were drawn before the fill above, so repeat)
                double lineStep = step;
                while (lineStep * static_cast<double>(ppb) < 6.0) lineStep *= 2.0;
                const long firstLine = static_cast<long>(std::floor(view.scrollX / (lineStep * ppb)));
                for (long i = std::max(0L, firstLine);; ++i) {
                    const double beat = static_cast<double>(i) * lineStep;
                    if (beat > static_cast<double>(kMaxBeats)) break;
                    const float x = std::floor(xAtBeat(view, g, beat));
                    if (x >= g.vel.x + g.vel.w) break;
                    const bool isBar = std::fmod(beat, static_cast<double>(bpb)) < 1e-6;
                    paint.vLine(x, g.vel.y, g.vel.h, g.vel, isBar ? theme::kGrid : kSubLine);
                }

                const float usable = std::max(1.0f, g.vel.h - 2.0f * kVelPad);
                const float baseY = g.vel.y + g.vel.h - kVelPad;
                const auto& notes = pattern.notes();
                auto drawBar = [&](std::size_t i, bool selected) {
                    const MidiNote& n = notes[i];
                    const float x = std::floor(xAtBeat(view, g, n.startBeat));
                    const float h = std::max(1.0f, std::floor(usable * static_cast<float>(n.velocity) / 127.0f));
                    paint.fill(RectPx{x - 1.0f, baseY - h, 3.0f, h}, g.vel, selected ? theme::kLoud : theme::kInk);
                };
                for (const bool selectedPass : {false, true}) {
                    for (std::size_t i = 0; i < notes.size(); ++i) {
                        if (notes[i].selected == selectedPass) drawBar(i, selectedPass);
                    }
                }

                paint.fill(g.velKeys, g.velKeys, theme::kPaper);
                words.centred("VEL", g.velKeys, g.velKeys, theme::kShade);
            }

            // ---- Scrollbars and corners ----
            {
                paint.fill(RectPx{g.vbar.x, g.ruler.y, kSb, kRulerH}, bounds, theme::kPaper);
                paint.fill(RectPx{g.vbar.x, g.vel.y, kSb, g.vel.h}, bounds, theme::kPaper);
                paint.fill(RectPx{g.inner.x, g.hbar.y, kKeysW, kSb}, bounds, theme::kPaper);
                paint.fill(RectPx{g.vbar.x, g.hbar.y, kSb, kSb}, bounds, theme::kPaper);
                paint.fill(RectPx{g.inner.x, g.inner.y, kKeysW, kRulerH}, bounds, theme::kPaper);

                paint.fill(g.hbar, g.hbar, kScrollTrack);
                paint.fill(g.vbar, g.vbar, kScrollTrack);
                if (g.hbar.w > 0.0f) {
                    const Thumb t = thumbFor(g.hbar.x, g.hbar.w, view.scrollX, g.maxScrollX, g.grid.w, g.totalW);
                    const bool active = view.drag == Drag::HScroll;
                    paint.fill(RectPx{t.start + 1.0f, g.hbar.y + 2.0f, std::max(1.0f, t.len - 2.0f), kSb - 4.0f},
                               g.hbar, active ? kScrollGrabActive : kScrollGrab);
                }
                if (g.vbar.h > 0.0f) {
                    const Thumb t = thumbFor(g.vbar.y, g.vbar.h, view.scrollY, g.maxScrollY, g.grid.h, kTotalH);
                    const bool active = view.drag == Drag::VScroll;
                    paint.fill(RectPx{g.vbar.x + 2.0f, t.start + 1.0f, kSb - 4.0f, std::max(1.0f, t.len - 2.0f)},
                               g.vbar, active ? kScrollGrabActive : kScrollGrab);
                }
            }

            // ---- Dividers and outline ----
            paint.hLine(g.inner.x, g.ruler.y + kRulerH - 1.0f, g.inner.w, bounds, theme::kInk);
            paint.hLine(g.inner.x, g.vel.y - 1.0f, g.inner.w, bounds, theme::kInk);
            paint.vLine(g.grid.x - 1.0f, g.inner.y, g.hbar.y - g.inner.y, bounds, theme::kInk);
            paint.outline(bounds, bounds, theme::kInk);
        });
}

} // namespace aura::ui

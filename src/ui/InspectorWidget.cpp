#include "ui/InspectorWidget.hpp"

#include "ui/PaintKit.hpp"
#include "ui/TextEdit.hpp"
#include "ui/TrackColours.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace aura::ui {

using namespace paintkit;

namespace {

bool visible(RectPx body) noexcept {
    return body.w >= InspectorWidget::kMinBodyW && body.h > 60.0f;
}

} // namespace

InspectorWidget::Geo InspectorWidget::geo(RectPx body, bool audioClip, float scrollY) noexcept {
    Geo g;
    const float x = body.x + kPad;
    const float w = std::max(0.0f, body.w - 2.0f * kPad);
    const float boxX = x + kLabelW;
    const float boxW = std::max(0.0f, w - kLabelW);
    float y = body.y + kPad - scrollY;

    g.trackHead = RectPx{x, y, w, kHeadH};
    y += kHeadH + 4.0f;
    g.name = RectPx{boxX, y, boxW, kBoxH};
    y += kBoxH + 6.0f;
    const float sw = std::min(kSwatch, boxW / static_cast<float>(g.swatch.size()));
    for (std::size_t i = 0; i < g.swatch.size(); ++i) {
        g.swatch[i] = RectPx{boxX + static_cast<float>(i) * sw, y, sw - 1.0f, kSwatch};
    }
    y += kSwatch + 8.0f;
    g.type = RectPx{x, y, w, 16.0f};
    y += 16.0f + 6.0f;
    g.vol = RectPx{boxX, y, boxW, kBoxH};
    y += kBoxH + 6.0f;
    g.pan = RectPx{boxX, y, boxW, kBoxH};
    y += kBoxH + 8.0f;
    g.mute = RectPx{boxX, y, 30.0f, kBtnH};
    g.solo = RectPx{boxX + 36.0f, y, 30.0f, kBtnH};
    y += kBtnH + 14.0f;

    g.clipHead = RectPx{x, y, w, kHeadH};
    y += kHeadH + 4.0f;
    g.clipName = RectPx{x, y, w, 16.0f};
    y += 18.0f;
    g.clipInfo = RectPx{x, y, w, 16.0f};
    y += 22.0f;
    if (audioClip) {
        for (RectPx& f : g.field) {
            f = RectPx{boxX, y, boxW, kBoxH};
            y += kBoxH + 4.0f;
        }
        y += 4.0f;
        g.btnA = RectPx{x, y, std::min(w, 90.0f), kBtnH};
    } else {
        const float half = std::max(0.0f, (w - 4.0f) * 0.5f);
        g.btnA = RectPx{x, y, half, kBtnH};
        g.btnB = RectPx{x + half + 4.0f, y, half, kBtnH};
    }
    return g;
}

float InspectorWidget::contentHeight(RectPx body, const InspectorView& v) noexcept {
    const Geo g = geo(body, v.hasClip && !v.clipMidi);
    float bottom = g.clipHead.y + g.clipHead.h;
    if (v.hasTrack) bottom = g.mute.y + g.mute.h + 14.0f + kHeadH;   // (down to the CLIP heading)
    if (v.hasTrack && v.hasClip) bottom = g.btnA.y + kBtnH;
    else if (v.hasTrack) bottom = g.clipName.y + g.clipName.h;
    return bottom + kPad - body.y;
}

float InspectorWidget::maxScroll(RectPx body, const InspectorView& v) noexcept {
    return std::max(0.0f, contentHeight(body, v) - body.h);
}

std::string InspectorWidget::numberText(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0.0) seconds = 0.0;
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.3f", seconds);
    return buf;
}

std::string InspectorWidget::panText(float pan) {
    const int pct = static_cast<int>(std::lround(std::abs(pan) * 100.0f));
    if (pct == 0) return "Pan  C";
    char buf[24];
    std::snprintf(buf, sizeof buf, "Pan  %c%d", pan < 0.0f ? 'L' : 'R', pct);
    return buf;
}

void InspectorWidget::beginEdit(InspectorState& s, int field) noexcept {
    const InspectorView& v = s.view;
    if (!v.hasTrack) return;
    if (field == InspectorState::Name) {
        s.editText = v.trackName;
    } else if (field >= InspectorState::Start && field <= InspectorState::FadeOut) {
        if (!v.hasClip || v.clipMidi) return;
        s.editText = numberText(v.seconds[static_cast<std::size_t>(field - 1)]);
    } else {
        return;
    }
    s.editField = field;
    s.editTrack = v.track;
    s.editClip = v.hasClip ? v.clip : -1;
    s.editAnchor = 0;   // everything selected: typing replaces the old text
    s.editCursor = s.editText.size();
}

void InspectorWidget::update(InspectorState& s, const MouseInputState& mouse, const MouseInputState& rawMouse,
                             RectPx body) noexcept {
    const InspectorView& v = s.view;
    if (!visible(body)) {   // hidden (folded, or too small): let go of anything in progress
        s.editField = InspectorState::None;
        s.drag = 0;
        return;
    }
    s.scrollY = std::clamp(s.scrollY, 0.0f, maxScroll(body, v));
    const bool overBody = pointInRect(body, mouse.x, mouse.y);
    if (overBody && mouse.wheelY != 0.0f && !mouse.ctrlHeld && s.editField == InspectorState::None && s.drag == 0) {
        s.scrollY = std::clamp(s.scrollY - mouse.wheelY * kWheelPx, 0.0f, maxScroll(body, v));
    }
    const Geo g = geo(body, v.hasClip && !v.clipMidi, s.scrollY);

    // A box being edited owns the keyboard until Enter, Esc or a click elsewhere.
    if (s.editField != InspectorState::None) {
        namespace te = textedit;
        const int f = s.editField;
        const bool isNumber = f != InspectorState::Name;
        const bool stale = !v.hasTrack || v.track != s.editTrack ||
                           (isNumber && (!v.hasClip || v.clipMidi || v.clip != s.editClip));
        const RectPx box = isNumber ? g.field[static_cast<std::size_t>(f - 1)] : g.name;
        const bool inBox = pointInRect(box, mouse.x, mouse.y);
        if (stale || rawMouse.deselectPressed) {   // Esc, or the selection moved on: cancel
            s.editField = InspectorState::None;
            return;
        }
        if (rawMouse.enterKey || (mouse.leftPressed && !inBox)) {
            if (!isNumber) {
                if (s.editText.find_first_not_of(' ') != std::string::npos && s.editText != v.trackName) {
                    s.renameReady = true;
                    s.renameText = s.editText;
                }
            } else {
                char* end = nullptr;
                const double val = std::strtod(s.editText.c_str(), &end);
                if (end != s.editText.c_str() && std::isfinite(val) && val >= 0.0) {
                    s.fieldReady = true;
                    s.fieldIndex = f;
                    s.fieldSeconds = val;
                }
            }
            s.editField = InspectorState::None;
            if (rawMouse.enterKey) return;
            // (a click elsewhere committed: it still acts below)
        } else {
            std::string& txt = s.editText;
            std::size_t& cur = s.editCursor;
            std::size_t& anc = s.editAnchor;
            cur = std::min(cur, txt.size());
            anc = std::min(anc, txt.size());
            const bool extend = rawMouse.shiftHeld;
            if (rawMouse.selectAllPressed) te::selectAll(txt, cur, anc);
            if (rawMouse.text[0] != '\0') te::insert(txt, cur, anc, rawMouse.text, isNumber ? kMaxNumberBytes : kMaxNameBytes);
            if (rawMouse.backspaceKey) te::backspace(txt, cur, anc);
            if (rawMouse.deleteKey) te::del(txt, cur, anc);
            if (rawMouse.leftKey) te::moveLeft(txt, cur, anc, extend);
            if (rawMouse.rightKey) te::moveRight(txt, cur, anc, extend);
            if (rawMouse.homeKey) te::moveHome(cur, anc, extend);
            if (rawMouse.endKey) te::moveEnd(txt, cur, anc, extend);
            return;
        }
    }

    // A slider being dragged follows the raw mouse, even outside the panel.
    if (s.drag != 0) {
        if (!rawMouse.leftDown || !v.hasTrack || v.track != s.dragTrack) {
            s.drag = 0;
            return;
        }
        const RectPx r = s.drag == 1 ? g.vol : g.pan;
        const float f = r.w > 0.0f ? std::clamp((rawMouse.x - r.x) / r.w, 0.0f, 1.0f) : 0.0f;
        if (s.drag == 1) {
            s.gainReady = true;
            s.newGain = f;
        } else {
            float p = f * 2.0f - 1.0f;
            if (std::abs(p) < kPanSnap) p = 0.0f;
            s.panReady = true;
            s.newPan = p;
        }
        return;
    }

    if (!v.hasTrack) return;
    const auto at = [&](RectPx r) { return overBody && pointInRect(r, mouse.x, mouse.y); };

    if (mouse.leftDoubleClicked) {
        if (at(g.name)) { beginEdit(s, InspectorState::Name); return; }
        if (at(g.vol)) { s.gainReady = true; s.newGain = 1.0f; return; }
        if (at(g.pan)) { s.panReady = true; s.newPan = 0.0f; return; }
    }
    if (!mouse.leftPressed) return;

    for (std::size_t i = 0; i < g.swatch.size(); ++i) {
        if (at(g.swatch[i])) {
            if (v.colour != static_cast<std::uint8_t>(i)) {
                s.colourReady = true;
                s.newColour = static_cast<std::uint8_t>(i);
            }
            return;
        }
    }
    if (at(g.vol) || at(g.pan)) {
        s.drag = at(g.vol) ? 1 : 2;
        s.dragTrack = v.track;
        const RectPx r = s.drag == 1 ? g.vol : g.pan;
        const float f = r.w > 0.0f ? std::clamp((mouse.x - r.x) / r.w, 0.0f, 1.0f) : 0.0f;
        if (s.drag == 1) {
            s.gainReady = true;
            s.newGain = f;
        } else {
            float p = f * 2.0f - 1.0f;
            if (std::abs(p) < kPanSnap) p = 0.0f;
            s.panReady = true;
            s.newPan = p;
        }
        return;
    }
    if (at(g.mute)) { s.muteReady = true; return; }
    if (at(g.solo)) { s.soloReady = true; return; }

    if (!v.hasClip) return;
    if (v.clipMidi) {
        if (at(g.btnA) && v.uses > 1) s.uniqueReady = true;
        else if (at(g.btnB)) s.duplicateReady = true;
    } else {
        for (int i = 0; i < 4; ++i) {
            if (at(g.field[static_cast<std::size_t>(i)])) { beginEdit(s, i + 1); return; }
        }
        if (at(g.btnA)) s.duplicateReady = true;
    }
}

void InspectorWidget::render(QuadBatch& batch, const InspectorState& s, const FontAtlas& font,
                             std::vector<GlyphQuadPx>& glyphScratch, RectPx body, int viewportW, int viewportH,
                             ScissorGuard::GlEnableFn glEnableFn, ScissorGuard::GlDisableFn glDisableFn,
                             ScissorGuard::GlScissorFn glScissorFn) const noexcept {
    if (viewportW <= 0 || viewportH <= 0 || !visible(body)) return;
    const InspectorView& v = s.view;
    const float scroll = std::clamp(s.scrollY, 0.0f, maxScroll(body, v));
    const Geo g = geo(body, v.hasClip && !v.clipMidi, scroll);

    drawClippedRegion(batch, body, viewportW, viewportH, glEnableFn, glDisableFn, glScissorFn,
        [&](QuadBatch& b) noexcept {
            const Painter paint{b, viewportW, viewportH};
            const TextPainter words{paint, font, glyphScratch};
            const float lineH = font.ascent() - font.descent();
            paint.fill(body, body, theme::kPaper);

            const auto head = [&](RectPx r, const char* title) {
                words.text(title, r.x, r.y + (r.h - lineH) * 0.5f - 2.0f, body, theme::kInk);
                paint.hLine(r.x, r.y + r.h - 1.0f, r.w, body, theme::kInk);
            };
            const auto label = [&](RectPx box, const char* text) {
                words.text(text, body.x + kPad, box.y + (box.h - lineH) * 0.5f, body, theme::kSoft);
            };
            const auto textBox = [&](RectPx box, const std::string& text, bool editing, bool enabled) {
                paint.fill(box, body, theme::kPaper);
                paint.outline(box, body, enabled ? theme::kInk : theme::kSoft);
                const RectPx inner{box.x + 1.0f, box.y, std::max(0.0f, box.w - 2.0f), box.h};
                const float x0 = box.x + 4.0f;
                const float ty = box.y + (box.h - lineH) * 0.5f;
                if (editing) {
                    const std::size_t lo = std::min(s.editCursor, s.editAnchor), hi = std::max(s.editCursor, s.editAnchor);
                    const float a = font.measureTextWidth(text.substr(0, std::min(lo, text.size())).c_str());
                    const float c = font.measureTextWidth(text.substr(0, std::min(hi, text.size())).c_str());
                    if (hi > lo) paint.fill(RectPx{x0 + a, box.y + 2.0f, c - a, box.h - 4.0f}, inner, theme::kGrid);
                    words.text(text.c_str(), x0, ty, inner, theme::kInk);
                    const float cx = x0 + font.measureTextWidth(text.substr(0, std::min(s.editCursor, text.size())).c_str());
                    paint.vLine(std::floor(cx), box.y + 2.0f, box.h - 4.0f, inner, theme::kInk);
                } else {
                    words.text(text.c_str(), x0, ty, inner, enabled ? theme::kInk : theme::kSoft);
                }
            };
            const auto button = [&](RectPx r, const char* text, bool on, bool enabled) {
                if (on) paint.fill(r, body, theme::kInk);
                paint.outline(r, body, enabled ? theme::kInk : theme::kSoft);
                words.centred(text, r, body, on ? theme::kPaper : (enabled ? theme::kInk : theme::kSoft));
            };

            // A thin bar on the right edge when the content is taller than the panel.
            const float most = maxScroll(body, v);
            if (most > 0.0f) {
                const float total = body.h + most;
                const float len = std::max(12.0f, body.h * body.h / total);
                const float top = body.y + (body.h - len) * (scroll / most);
                paint.fill(RectPx{body.x + body.w - kScrollbarW, top, kScrollbarW - 1.0f, len}, body, theme::kSoft);
            }

            head(g.trackHead, "TRACK");
            if (!v.hasTrack) {
                words.text("No track selected.", g.name.x - kLabelW, g.name.y + 2.0f, body, theme::kSoft);
                return;
            }

            label(g.name, "Name");
            textBox(g.name, s.editField == InspectorState::Name ? s.editText : v.trackName,
                    s.editField == InspectorState::Name, true);

            label(g.swatch[0], "Colour");
            for (std::size_t i = 0; i < g.swatch.size(); ++i) {
                const RectPx r = g.swatch[i];
                if (i == 0) {
                    paint.fill(r, body, theme::kPaper);
                    paint.hLine(r.x, r.y + r.h * 0.5f, r.w, body, theme::kSoft);   // "none": a bare box with a dash
                } else {
                    paint.fill(r, body, kTrackColours[i]);
                }
                paint.outline(r, body, v.colour == i ? theme::kInk : theme::kGrid);
                if (v.colour == i) paint.outline(RectPx{r.x + 1.0f, r.y + 1.0f, r.w - 2.0f, r.h - 2.0f}, body, theme::kInk);
            }

            char line[64];
            std::snprintf(line, sizeof line, "%s - %d clip%s", v.midi ? "MIDI track" : "Audio track", v.clipCount,
                          v.clipCount == 1 ? "" : "s");
            words.text(line, g.type.x, g.type.y, body, theme::kSoft);

            // Volume and pan: a bar filled to the value, the number on top.
            label(g.vol, "Volume");
            paint.outline(g.vol, body, theme::kInk);
            const float gv = std::clamp(v.gain, 0.0f, 1.0f);
            paint.fill(RectPx{g.vol.x + 1.0f, g.vol.y + 1.0f, (g.vol.w - 2.0f) * gv, g.vol.h - 2.0f}, body, theme::kGrid);
            std::snprintf(line, sizeof line, "%d%%", static_cast<int>(std::lround(gv * 100.0f)));
            words.centred(line, g.vol, body, theme::kInk);

            label(g.pan, "Pan");
            paint.outline(g.pan, body, theme::kInk);
            const float pv = std::clamp(v.pan, -1.0f, 1.0f);
            const float mid = g.pan.x + g.pan.w * 0.5f;
            const float edge = g.pan.x + g.pan.w * (pv * 0.5f + 0.5f);
            paint.fill(RectPx{std::min(mid, edge), g.pan.y + 1.0f, std::abs(edge - mid), g.pan.h - 2.0f}, body, theme::kGrid);
            paint.vLine(std::floor(mid), g.pan.y + 1.0f, g.pan.h - 2.0f, body, theme::kInk);
            words.centred(panText(pv).c_str() + 5, g.pan, body, theme::kInk);   // skip the "Pan  " prefix

            button(g.mute, "M", v.mute, true);
            button(g.solo, "S", v.solo, true);

            head(g.clipHead, "CLIP");
            if (!v.hasClip) {
                words.text("No clip selected.", g.clipName.x, g.clipName.y, body, theme::kSoft);
                return;
            }
            words.text(v.clipName.c_str(), g.clipName.x, g.clipName.y, RectPx{g.clipName.x, g.clipName.y, g.clipName.w, g.clipName.h}, theme::kInk);
            words.text(v.clipInfo.c_str(), g.clipInfo.x, g.clipInfo.y, RectPx{g.clipInfo.x, g.clipInfo.y, g.clipInfo.w, g.clipInfo.h}, theme::kSoft);
            if (v.clipMidi) {
                button(g.btnA, "Make unique", false, v.uses > 1);
                button(g.btnB, "Duplicate", false, true);
            } else {
                static const char* const kNames[4] = {"Start", "Length", "Fade in", "Fade out"};
                for (int i = 0; i < 4; ++i) {
                    const RectPx f = g.field[static_cast<std::size_t>(i)];
                    const bool editing = s.editField == i + 1;
                    label(f, kNames[i]);
                    textBox(f, editing ? s.editText : numberText(v.seconds[static_cast<std::size_t>(i)]), editing, true);
                    words.text("s", f.x + f.w - 10.0f, f.y + (f.h - lineH) * 0.5f, f, theme::kSoft);   // the unit: seconds
                }
                button(g.btnA, "Duplicate", false, true);
            }
        });
}

} // namespace aura::ui

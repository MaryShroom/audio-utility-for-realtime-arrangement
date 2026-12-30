#include "ui/FxPanelWidget.hpp"

#include "ui/PaintKit.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace aura::ui {

using namespace paintkit;

int FxPanelWidget::selected(const InspectorView& v, int sel) noexcept {
    const auto n = static_cast<int>(InspectorView::kFxSlots);
    if (sel >= 0 && sel < n && v.fx[static_cast<std::size_t>(sel)].used) return sel;
    for (int i = 0; i < n; ++i) {
        if (v.fx[static_cast<std::size_t>(i)].used) return i;
    }
    return -1;
}

FxPanelWidget::Geo FxPanelWidget::geo(RectPx c, const InspectorView& v, int sel) noexcept {
    Geo g;
    const float x = c.x + kPad;
    const float w = std::max(0.0f, c.w - 2.0f * kPad);
    float y = c.y + 4.0f;
    g.slot = selected(v, sel);
    if (g.slot < 0) {
        g.message = RectPx{x, y + 2.0f, w, 16.0f};
        return g;
    }
    const InspectorView::FxSlot& fx = v.fx[static_cast<std::size_t>(g.slot)];
    // [<] [>] name ............ [On]
    g.prev = RectPx{x, y, kStepW, kRowH};
    g.next = RectPx{x + kStepW + 2.0f, y, kStepW, kRowH};
    g.on = RectPx{x + w - kOnW, y, kOnW, kRowH};
    const float nameX = g.next.x + kStepW + 8.0f;
    g.name = RectPx{nameX, y, std::max(0.0f, g.on.x - 6.0f - nameX), kRowH};
    y += kRowPitch + 4.0f;
    if (fx.hasGui) {
        g.open = RectPx{x, y, std::min(kOpenW, w), kRowH};
        y += kRowPitch + 4.0f;
    }
    if (fx.hasSidechain) {
        g.sidechain = RectPx{x, y, std::min(2.0f * kOpenW, w), kRowH};
        y += kRowPitch + 4.0f;
    }
    g.params = std::clamp(fx.paramCount, 0, 4);
    if (g.params > 0) {
        const int cols = std::clamp(static_cast<int>((w + kColGap) / (kMinColW + kColGap)), 1, g.params);
        const float colW = (w - kColGap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
        for (int p = 0; p < g.params; ++p) {
            const int col = p % cols;
            const int row = p / cols;
            g.param[static_cast<std::size_t>(p)] = RectPx{
                x + static_cast<float>(col) * (colW + kColGap), y + static_cast<float>(row) * kRowPitch, colW, kRowH};
        }
    }
    return g;
}

void FxPanelWidget::update(InspectorState& s, const MouseInputState& mouse, RectPx content) noexcept {
    if (!(content.w > 0.0f) || !(content.h > 0.0f)) { s.fxpDrag = false; return; }   // folded or hidden
    const InspectorView& v = s.view;
    const Geo g = geo(content, v, s.fxSel);

    // A slider that is held follows the mouse until the button is let go.
    if (s.fxpDrag) {
        const auto slot = static_cast<std::size_t>(std::clamp(s.fxpSlot, 0, static_cast<int>(InspectorView::kFxSlots) - 1));
        const int par = s.fxpParam;
        const bool gone = g.slot != s.fxpSlot || par < 0 || par >= g.params || !v.fx[slot].used;
        if (gone) { s.fxpDrag = false; return; }
        if (!mouse.leftDown || mouse.leftReleased) {
            s.fxpDrag = false;
            const float now = v.fx[slot].params[static_cast<std::size_t>(par)].value;
            if (now != s.fxpFrom) {   // the finished drag is one undo step
                s.fxCommitReady = true;
                s.fxSlot = s.fxpSlot;
                s.fxParam = par;
                s.fxCommitFrom = s.fxpFrom;
                s.fxCommitTo = now;
            }
            return;
        }
        const RectPx r = g.param[static_cast<std::size_t>(par)];
        s.fxParamReady = true;
        s.fxSlot = s.fxpSlot;
        s.fxParam = par;
        s.newFxNorm = r.w > 0.0f ? std::clamp((mouse.x - r.x) / r.w, 0.0f, 1.0f) : 0.0f;
        return;
    }

    if (g.slot < 0 || !(mouse.leftPressed || mouse.leftDoubleClicked)) return;
    const auto at = [&](RectPx r) { return r.w > 0.0f && r.h > 0.0f && pointInRect(r, mouse.x, mouse.y); };
    const auto slotIdx = static_cast<std::size_t>(g.slot);

    for (int p = 0; p < g.params; ++p) {
        const RectPx r = g.param[static_cast<std::size_t>(p)];
        if (!at(r)) continue;
        s.fxSlot = g.slot;
        s.fxParam = p;
        if (v.fx[slotIdx].params[static_cast<std::size_t>(p)].choice) {
            if (mouse.leftPressed) s.fxChoiceReady = true;
        } else if (mouse.leftDoubleClicked) {
            s.fxResetReady = true;
        } else {
            s.fxpDrag = true;
            s.fxpSlot = g.slot;
            s.fxpParam = p;
            s.fxpFrom = v.fx[slotIdx].params[static_cast<std::size_t>(p)].value;
            s.fxParamReady = true;
            s.newFxNorm = r.w > 0.0f ? std::clamp((mouse.x - r.x) / r.w, 0.0f, 1.0f) : 0.0f;
        }
        return;
    }
    if (!mouse.leftPressed) return;

    if (at(g.on)) { s.fxBypassReady = true; s.fxSlot = g.slot; return; }
    if (at(g.open)) { s.fxOpenReady = true; s.fxSlot = g.slot; return; }
    if (at(g.sidechain)) { s.fxSidechainReady = true; s.fxSlot = g.slot; return; }
    if (at(g.prev) || at(g.next)) {   // the previous / next effect of the chain
        const int dir = at(g.next) ? 1 : -1;
        const int n = static_cast<int>(InspectorView::kFxSlots);
        for (int i = g.slot + dir; i >= 0 && i < n; i += dir) {
            if (v.fx[static_cast<std::size_t>(i)].used) { s.fxSel = i; break; }
        }
    }
}

void FxPanelWidget::render(QuadBatch& batch, const InspectorState& s, const FontAtlas& font,
                           std::vector<GlyphQuadPx>& glyphScratch, RectPx content, int viewportW, int viewportH,
                           ScissorGuard::GlEnableFn glEnableFn, ScissorGuard::GlDisableFn glDisableFn,
                           ScissorGuard::GlScissorFn glScissorFn) const noexcept {
    if (viewportW <= 0 || viewportH <= 0 || content.w <= 0.0f || content.h <= 0.0f) return;
    const InspectorView& v = s.view;
    const Geo g = geo(content, v, s.fxSel);

    drawClippedRegion(batch, content, viewportW, viewportH, glEnableFn, glDisableFn, glScissorFn,
        [&](QuadBatch& b) noexcept {
            const Painter paint{b, viewportW, viewportH};
            const TextPainter words{paint, font, glyphScratch};
            const float lineH = font.ascent() - font.descent();
            paint.fill(content, content, theme::kPaper);

            const auto button = [&](RectPx r, const char* text, bool on, bool enabled) {
                if (on) paint.fill(r, content, theme::kInk);
                paint.outline(r, content, enabled ? theme::kInk : theme::kSoft);
                words.centred(text, r, content, on ? theme::kPaper : (enabled ? theme::kInk : theme::kSoft));
            };

            if (g.slot < 0) {
                words.text(v.fxAvailable ? "No effects. Add one in the inspector's FX tab." : "No track selected.",
                           g.message.x, g.message.y, g.message, theme::kSoft);
                return;
            }
            const InspectorView::FxSlot& fx = v.fx[static_cast<std::size_t>(g.slot)];
            const ColorRgb ink = fx.bypassed ? theme::kSoft : theme::kInk;
            button(g.prev, "<", false, true);
            button(g.next, ">", false, true);
            char title[64];
            std::snprintf(title, sizeof title, "%s  -  %s", fx.name, v.fxTargetName);
            // Latency (only when there is some), right-aligned in the name box; the title gives way to it.
            float titleW = g.name.w;
            if (v.fxChainLatency > 0 || fx.latency > 0) {
                const double ms = 1000.0 / std::max(1.0, v.fxSampleRate);
                char lat[64];
                if (v.fxChainLatency != fx.latency) {
                    std::snprintf(lat, sizeof lat, "Latency %u smp (%.1f ms), chain %u", fx.latency,
                                  static_cast<double>(fx.latency) * ms, v.fxChainLatency);
                } else {
                    std::snprintf(lat, sizeof lat, "Latency %u smp (%.1f ms)", fx.latency, static_cast<double>(fx.latency) * ms);
                }
                const float lw = font.measureTextWidth(lat);
                if (lw < g.name.w * 0.6f) {
                    words.text(lat, g.name.x + g.name.w - lw, g.name.y + (g.name.h - lineH) * 0.5f, g.name, theme::kSoft);
                    titleW = g.name.w - lw - 8.0f;
                }
            }
            words.text(fitTextEllipsis(font, title, titleW).c_str(), g.name.x, g.name.y + (g.name.h - lineH) * 0.5f, g.name, ink);
            button(g.on, "On", !fx.bypassed, true);
            if (fx.hasGui) button(g.open, fx.guiOpen ? "Close window" : "Open window", fx.guiOpen, true);
            if (fx.hasSidechain) {
                char text[64];
                std::snprintf(text, sizeof text, "Sidechain: %s  (click for the next track)", fx.sidechainName);
                button(g.sidechain, text, false, true);
            }
            for (int p = 0; p < g.params; ++p) {
                const RectPx r = g.param[static_cast<std::size_t>(p)];
                const InspectorView::FxParam& fp = fx.params[static_cast<std::size_t>(p)];
                paint.outline(r, content, ink);
                if (!fp.choice) {
                    paint.fill(RectPx{r.x + 1.0f, r.y + 1.0f, (r.w - 2.0f) * std::clamp(fp.norm, 0.0f, 1.0f), r.h - 2.0f},
                               content, theme::kGrid);
                }
                const float ty = r.y + (r.h - lineH) * 0.5f;
                words.text(fp.name, r.x + 4.0f, ty, r, ink);
                words.text(fp.text, r.x + r.w - 4.0f - font.measureTextWidth(fp.text), ty, r, ink);
                if (fp.driven) {   // a lane drives it: a red square, hollow when a hand move took it
                    const RectPx sq{r.x + r.w - 6.0f, r.y + 1.0f, 5.0f, 5.0f};
                    if (!fp.handed) { paint.fill(sq, content, theme::kLoud); }
                    else { paint.outline(sq, content, theme::kLoud); }
                }
            }
        });
}

} // namespace aura::ui

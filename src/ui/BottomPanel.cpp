#include "ui/BottomPanel.hpp"
#include "ui/Icons.hpp"
#include "ui/PaintKit.hpp"

#include <algorithm>
#include <cmath>

namespace aura::ui {
namespace {

using namespace paintkit;

constexpr float kMixerTabW = 84.0f;
constexpr float kRollTabW = 104.0f;
constexpr float kTabGap = 4.0f;
constexpr float kToggleBtnW = 24.0f;
constexpr float kSnapBtnW = 40.0f;
constexpr float kSnapGap = 4.0f;
constexpr float kFloatBtnW = 24.0f;   // the pop-out button in the docked tab strip, the dock button in the title bar
constexpr float kIconPx = 16.0f;      // the icons are baked at this size: draw them 1:1
constexpr float kRightPad = 6.0f;
constexpr float kSnapLabelGap = 8.0f;

RectPx tabRect(RectPx panel, int index) noexcept {
    const float x = index == 0 ? panel.x : panel.x + kMixerTabW + kTabGap;
    const float w = index == 0 ? kMixerTabW : kRollTabW;
    return RectPx{x, panel.y, w, BottomPanel::kTabH};
}

// The collapse arrow and the FLOAT button sit at the right end of the docked strip. A floating
// panel has neither: it has no bottom edge to fold into, and its title bar has DOCK.
bool toggleFits(RectPx panel, bool floating) noexcept {
    if (floating) return false;
    return panel.w >= (kMixerTabW + kTabGap + kRollTabW + kToggleBtnW + kSnapGap + kFloatBtnW + kRightPad + 16.0f);
}

RectPx toggleButton(RectPx panel) noexcept {
    return RectPx{
        panel.x + panel.w - kRightPad - kToggleBtnW,
        panel.y,
        kToggleBtnW,
        BottomPanel::kTabH
    };
}

RectPx floatButton(RectPx panel) noexcept {
    const RectPx t = toggleButton(panel);
    return RectPx{t.x - kSnapGap - kFloatBtnW, panel.y, kFloatBtnW, BottomPanel::kTabH};
}

float reservedRight(RectPx panel, bool floating) noexcept {
    return toggleFits(panel, floating) ? (kToggleBtnW + kSnapGap + kFloatBtnW + kSnapGap) : 0.0f;
}

// Snap buttons exist only if the strip is wide enough for tabs, toggle, and buttons.
bool snapFits(RectPx panel, bool collapsed, bool floating) noexcept {
    if (collapsed) return false;
    const float need = kMixerTabW + kTabGap + kRollTabW + 3.0f * kSnapBtnW + 2.0f * kSnapGap +
                       reservedRight(panel, floating) + kRightPad + 70.0f;
    return panel.w >= need;
}

RectPx snapButton(RectPx panel, int i, bool floating) noexcept {
    const float total = 3.0f * kSnapBtnW + 2.0f * kSnapGap;
    const float startX = panel.x + panel.w - kRightPad - reservedRight(panel, floating) - total;
    return RectPx{startX + static_cast<float>(i) * (kSnapBtnW + kSnapGap), panel.y, kSnapBtnW, BottomPanel::kTabH};
}

// An icon from the atlas, centred in `slot` at its baked size (whole pixels, so it stays sharp).
void drawIconIn(QuadBatch& batch, const IconAtlas& icons, IconId id, RectPx slot,
                int viewportW, int viewportH, ColorRgb colour) noexcept {
    const float size = static_cast<float>(icons.iconPixelSize() > 0 ? icons.iconPixelSize() : static_cast<int>(kIconPx));
    const RectPx r{
        std::floor(slot.x + (slot.w - size) * 0.5f),
        std::floor(slot.y + (slot.h - size) * 0.5f),
        size, size};
    const RectNdc ndc = toNdc(r, viewportW, viewportH);
    icons.drawIcon(batch, id, ndc.left, ndc.bottom, ndc.right, ndc.top, colour.r, colour.g, colour.b);
}

RectPx dockButton(RectPx frame) noexcept {
    return RectPx{frame.x + frame.w - kFloatBtnW - 3.0f, frame.y + 1.0f, kFloatBtnW, BottomPanel::kFloatTitleH - 2.0f};
}

const char* snapLabel(int i) noexcept {
    switch (i) {
        case 0: return "1/4";
        case 1: return "1/8";
        default: return "1/16";
    }
}

} // namespace

void BottomPanel::update(
    BottomPanelState& state,
    PianoRollState& roll,
    const MouseInputState& mouse,
    RectPx panel,
    RectPx resizeHandle,
    float minPanelH,
    float maxPanelH
) noexcept {
    if (state.resizing) {
        if (!mouse.leftDown || mouse.leftReleased) {
            state.resizing = false;
        } else {
            // Dragging the handle upward decreases mouse.y and increases panel height.
            const float deltaY = state.resizeStartY - mouse.y;
            const float lo = (minPanelH > 0.0f) ? minPanelH : kTabH;
            const float hi = (maxPanelH >= lo) ? maxPanelH : 100000.0f;
            state.customHeightPx = std::clamp(state.resizeStartHeight + deltaY, lo, hi);
        }
        return;
    }

    if (!mouse.leftPressed) return;

    if (resizeHandle.w > 0.0f && resizeHandle.h > 0.0f &&
        pointInRect(resizeHandle, mouse.x, mouse.y)) {
        if (mouse.leftDoubleClicked) {
            state.collapsed = true;
            return;
        }

        if (state.collapsed) state.collapsed = false;

        state.resizing = true;
        state.resizeStartY = mouse.y;
        state.resizeStartHeight = panel.h;
        return;
    }

    if (toggleFits(panel, state.floating) && pointInRect(toggleButton(panel), mouse.x, mouse.y)) {
        state.collapsed = !state.collapsed;
        return;
    }

    if (toggleFits(panel, state.floating) && pointInRect(floatButton(panel), mouse.x, mouse.y)) {
        state.floating = true;   // pops out where it was last, or near the bottom the first time
        state.collapsed = false;
        return;
    }

    if (pointInRect(tabRect(panel, 0), mouse.x, mouse.y)) {
        state.tab = BottomPanelState::Tab::Mixer;
        state.collapsed = false;
        return;
    }

    if (pointInRect(tabRect(panel, 1), mouse.x, mouse.y)) {
        state.tab = BottomPanelState::Tab::PianoRoll;
        state.collapsed = false;
        return;
    }

    if (state.tab == BottomPanelState::Tab::PianoRoll && snapFits(panel, state.collapsed, state.floating)) {
        for (int i = 0; i < 3; ++i) {
            if (pointInRect(snapButton(panel, i, state.floating), mouse.x, mouse.y)) {
                roll.snapIndex = static_cast<std::uint8_t>(i);
                return;
            }
        }
    }
}

RectPx BottomPanel::floatingRect(const BottomPanelState& state, int viewportW, int viewportH) noexcept {
    const float vw = static_cast<float>(std::max(1, viewportW));
    const float vh = static_cast<float>(std::max(1, viewportH));
    RectPx r = state.floatRect;
    if (!(r.w > 0.0f) || !(r.h > 0.0f)) {   // first time (or not a number): near the old bottom spot
        r.w = std::min(600.0f, vw - 16.0f);
        r.h = std::min(290.0f, vh - 16.0f);
        r.x = (vw - r.w) * 0.5f;
        r.y = vh - r.h - 16.0f;
    }
    r.w = std::clamp(r.w, std::min(kFloatMinW, vw), vw);
    r.h = std::clamp(r.h, std::min(kFloatMinH, vh), vh);
    r.x = std::clamp(r.x, 0.0f, vw - r.w);
    r.y = std::clamp(r.y, 0.0f, vh - r.h);
    return RectPx{std::floor(r.x), std::floor(r.y), std::floor(r.w), std::floor(r.h)};
}

bool BottomPanel::updateFloating(
    BottomPanelState& state,
    const MouseInputState& mouse,
    int viewportW,
    int viewportH
) noexcept {
    state.floatRect = floatingRect(state, viewportW, viewportH);
    const RectPx r = state.floatRect;

    if (state.floatDrag != BottomPanelState::FloatDrag::None) {
        if (!mouse.leftDown || mouse.leftReleased) {
            state.floatDrag = BottomPanelState::FloatDrag::None;
        } else {
            const float dx = mouse.x - state.floatDragStartX;
            const float dy = mouse.y - state.floatDragStartY;
            RectPx n = state.floatDragStartRect;
            if (state.floatDrag == BottomPanelState::FloatDrag::Move) {
                n.x += dx;
                n.y += dy;
            } else {
                n.w += dx;
                n.h += dy;
            }
            state.floatRect = n;
            state.floatRect = floatingRect(state, viewportW, viewportH);
        }
        return true;   // the release frame still belongs to the drag
    }

    if (!mouse.leftPressed || !pointInRect(r, mouse.x, mouse.y)) return false;

    auto dock = [&]() noexcept {
        state.floating = false;
        state.collapsed = false;
    };

    if (pointInRect(dockButton(r), mouse.x, mouse.y)) {
        dock();
        return true;
    }

    if (pointInRect(RectPx{r.x, r.y, r.w, kFloatTitleH}, mouse.x, mouse.y)) {
        if (mouse.leftDoubleClicked) {
            dock();
            return true;
        }
        state.floatDrag = BottomPanelState::FloatDrag::Move;
    } else if (mouse.x >= r.x + r.w - kFloatEdge || mouse.y >= r.y + r.h - kFloatEdge) {
        state.floatDrag = BottomPanelState::FloatDrag::Resize;
    } else {
        return false;   // the tab strip or the body
    }
    state.floatDragStartX = mouse.x;
    state.floatDragStartY = mouse.y;
    state.floatDragStartRect = r;
    return true;
}

void BottomPanel::renderFloatingFrame(
    QuadBatch& batch,
    const BottomPanelState& state,
    const FontAtlas& font,
    const IconAtlas& icons,
    std::vector<GlyphQuadPx>& glyphScratch,
    RectPx frame,
    int viewportW,
    int viewportH,
    ScissorGuard::GlEnableFn glEnableFn,
    ScissorGuard::GlDisableFn glDisableFn,
    ScissorGuard::GlScissorFn glScissorFn,
    bool borderOnly
) const noexcept {
    if (viewportW <= 0 || viewportH <= 0 || frame.w <= 0.0f || frame.h <= 0.0f) return;

    constexpr float kShadow = 3.0f;
    const RectPx region{frame.x, frame.y, frame.w + kShadow, frame.h + kShadow};
    drawClippedRegion(
        batch, region, viewportW, viewportH, glEnableFn, glDisableFn, glScissorFn,
        [&](QuadBatch& b) noexcept {
            const Painter paint{b, viewportW, viewportH};
            const TextPainter words{paint, font, glyphScratch};

            if (borderOnly) {
                paint.outline(frame, region, theme::kInk);
                paint.outline(RectPx{frame.x + 1.0f, frame.y + 1.0f, frame.w - 2.0f, frame.h - 2.0f}, region, theme::kInk);
                return;
            }

            paint.fill(RectPx{frame.x + kShadow, frame.y + kShadow, frame.w, frame.h}, region, theme::kSoft);
            paint.fill(frame, region, theme::kPaper);

            const RectPx title{frame.x, frame.y, frame.w, kFloatTitleH};
            const bool dragging = state.floatDrag == BottomPanelState::FloatDrag::Move;
            paint.fill(title, region, theme::kInk);
            const char* name = (state.tab == BottomPanelState::Tab::PianoRoll) ? "PIANO ROLL" : "MIXER";
            words.text(name, frame.x + 8.0f,
                       std::floor(title.y + (kFloatTitleH - (font.ascent() - font.descent())) / 2.0f),
                       region, theme::kPaper);

            const RectPx dock = dockButton(frame);
            paint.fill(dock, region, dragging ? theme::kShade : theme::kPaper);
            paint.outline(dock, region, theme::kPaper);
            drawIconIn(b, icons, IconId::DockIn, dock, viewportW, viewportH,
                       dragging ? theme::kPaper : theme::kInk);

            // Three small steps in the bottom right corner: the edges resize.
            for (int i = 0; i < 3; ++i) {
                const float o = 3.0f + 3.0f * static_cast<float>(i);
                paint.fill(RectPx{frame.x + frame.w - o - 1.0f, frame.y + frame.h - 3.0f, 2.0f, 1.0f}, region, theme::kSoft);
                paint.fill(RectPx{frame.x + frame.w - 3.0f, frame.y + frame.h - o - 1.0f, 1.0f, 2.0f}, region, theme::kSoft);
            }
        });
}

void BottomPanel::renderTabBar(
    QuadBatch& batch,
    const BottomPanelState& state,
    const PianoRollState& roll,
    const FontAtlas& font,
    const IconAtlas& icons,
    std::vector<GlyphQuadPx>& glyphScratch,
    RectPx panel,
    int viewportW,
    int viewportH,
    ScissorGuard::GlEnableFn glEnableFn,
    ScissorGuard::GlDisableFn glDisableFn,
    ScissorGuard::GlScissorFn glScissorFn
) const noexcept {
    if (viewportW <= 0 || viewportH <= 0 || panel.w <= 0.0f || panel.h < kTabH) return;

    const float stripH = (state.collapsed || panel.h <= kTabH + BottomPanel::kBodyGap)
        ? kTabH : kTabH + BottomPanel::kBodyGap;
    const RectPx strip{panel.x, panel.y, panel.w, stripH};
    drawClippedRegion(
        batch, strip, viewportW, viewportH, glEnableFn, glDisableFn, glScissorFn,
        [&](QuadBatch& b) noexcept {
            const Painter paint{b, viewportW, viewportH};
            const TextPainter words{paint, font, glyphScratch};

            paint.fill(strip, strip, theme::kPaper);

            const bool rollActive = (state.tab == BottomPanelState::Tab::PianoRoll);
            const char* names[2] = {"MIXER", "PIANO ROLL"};
            for (int i = 0; i < 2; ++i) {
                const bool active = !state.collapsed && ((i == 0) != rollActive);
                const RectPx r = tabRect(panel, i);
                paint.fill(r, strip, active ? theme::kInk : theme::kPaper);
                paint.outline(r, strip, theme::kInk);
                words.centred(names[i], r, strip, active ? theme::kPaper : theme::kInk);
            }

            if (snapFits(panel, state.collapsed, state.floating) && rollActive) {
                const RectPx first = snapButton(panel, 0, state.floating);
                const float labelW = font.measureTextWidth("SNAP");
                words.text(
                    "SNAP", std::floor(first.x - kSnapLabelGap - labelW),
                    std::floor(panel.y + (kTabH - (font.ascent() - font.descent())) / 2.0f),
                    strip, theme::kInk);
                for (int i = 0; i < 3; ++i) {
                    const RectPx r = snapButton(panel, i, state.floating);
                    const bool on = (roll.snapIndex == i);
                    paint.fill(r, strip, on ? theme::kInk : theme::kPaper);
                    paint.outline(r, strip, theme::kInk);
                    words.centred(snapLabel(i), r, strip, on ? theme::kPaper : theme::kInk);
                }
            }


            if (toggleFits(panel, state.floating)) {
                const RectPx fr = floatButton(panel);
                paint.fill(fr, strip, theme::kPaper);
                paint.outline(fr, strip, theme::kInk);
                drawIconIn(b, icons, IconId::FloatOut, fr, viewportW, viewportH, theme::kInk);

                const RectPx tr = toggleButton(panel);
                paint.fill(tr, strip, theme::kPaper);
                paint.outline(tr, strip, theme::kInk);
                // Arrow points where the panel goes: down to tuck it away, up to bring it back.
                drawChevronIcon(b, tr, viewportW, viewportH,
                                state.collapsed ? ChevronDir::Up : ChevronDir::Down, theme::kInk);
            }
        });
}

} // namespace aura::ui

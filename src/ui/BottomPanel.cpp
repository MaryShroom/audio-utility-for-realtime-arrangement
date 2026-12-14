#include "ui/BottomPanel.hpp"
#include "ui/Icons.hpp"
#include "ui/PaintKit.hpp"

#include <algorithm>
#include <cmath>

namespace aura::ui {
namespace {

using namespace paintkit;

constexpr float kMixerTabW = 96.0f;
constexpr float kRollTabW = 120.0f;
constexpr float kToggleBtnW = 24.0f;
constexpr float kSnapBtnW = 40.0f;
constexpr float kSnapGap = 4.0f;
constexpr float kRightPad = 6.0f;
constexpr float kSnapLabelGap = 8.0f;

constexpr ColorRgb kTabIdle{0.86f, 0.86f, 0.85f};

RectPx tabRect(RectPx panel, int index) noexcept {
    const float x = index == 0 ? panel.x : panel.x + kMixerTabW - 1.0f;
    const float w = index == 0 ? kMixerTabW : kRollTabW;
    return RectPx{x, panel.y, w, BottomPanel::kTabH};
}

bool toggleFits(RectPx panel) noexcept {
    return panel.w >= (kMixerTabW + kRollTabW + kToggleBtnW + kRightPad + 16.0f);
}

RectPx toggleButton(RectPx panel) noexcept {
    return RectPx{
        panel.x + panel.w - kRightPad - kToggleBtnW,
        panel.y + 2.0f,
        kToggleBtnW,
        BottomPanel::kTabH - 4.0f
    };
}

// Snap buttons exist only if the strip is wide enough for tabs, toggle, and buttons.
bool snapFits(RectPx panel, bool collapsed) noexcept {
    if (collapsed) return false;
    const float reservedToggle = toggleFits(panel) ? (kToggleBtnW + kSnapGap) : 0.0f;
    const float need = kMixerTabW + kRollTabW + 3.0f * kSnapBtnW + 2.0f * kSnapGap + reservedToggle + kRightPad + 70.0f;
    return panel.w >= need;
}

RectPx snapButton(RectPx panel, int i) noexcept {
    const float reservedToggle = toggleFits(panel) ? (kToggleBtnW + kSnapGap) : 0.0f;
    const float total = 3.0f * kSnapBtnW + 2.0f * kSnapGap;
    const float startX = panel.x + panel.w - kRightPad - reservedToggle - total;
    return RectPx{startX + static_cast<float>(i) * (kSnapBtnW + kSnapGap), panel.y + 2.0f, kSnapBtnW, BottomPanel::kTabH - 4.0f};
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

    if (toggleFits(panel) && pointInRect(toggleButton(panel), mouse.x, mouse.y)) {
        state.collapsed = !state.collapsed;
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

    if (state.tab == BottomPanelState::Tab::PianoRoll && snapFits(panel, state.collapsed)) {
        for (int i = 0; i < 3; ++i) {
            if (pointInRect(snapButton(panel, i), mouse.x, mouse.y)) {
                roll.snapIndex = static_cast<std::uint8_t>(i);
                return;
            }
        }
    }
}

void BottomPanel::renderTabBar(
    QuadBatch& batch,
    const BottomPanelState& state,
    const PianoRollState& roll,
    const FontAtlas& font,
    std::vector<GlyphQuadPx>& glyphScratch,
    RectPx panel,
    int viewportW,
    int viewportH,
    ScissorGuard::GlEnableFn glEnableFn,
    ScissorGuard::GlDisableFn glDisableFn,
    ScissorGuard::GlScissorFn glScissorFn
) const noexcept {
    if (viewportW <= 0 || viewportH <= 0 || panel.w <= 0.0f || panel.h < kTabH) return;

    const RectPx strip{panel.x, panel.y, panel.w, kTabH};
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
                paint.fill(r, strip, active ? theme::kPaper : kTabIdle);
                paint.outline(r, strip, theme::kInk);
                words.centred(names[i], r, strip, active ? theme::kInk : theme::kShade);
            }

            // The line under the strip belongs to the content panel's outline, except under the
            // active tab where we open a gap so the tab looks joined to the panel.
            paint.hLine(strip.x, strip.y + kTabH - 1.0f, strip.w, strip, theme::kInk);

            if (!state.collapsed) {
                const RectPx act = tabRect(panel, rollActive ? 1 : 0);
                paint.fill(RectPx{act.x + 1.0f, strip.y + kTabH - 1.0f, act.w - 2.0f, 1.0f}, strip, theme::kPaper);
            }

            if (snapFits(panel, state.collapsed) && rollActive) {
                const RectPx first = snapButton(panel, 0);
                const float labelW = font.measureTextWidth("SNAP");
                words.text(
                    "SNAP", std::floor(first.x - kSnapLabelGap - labelW),
                    std::floor(panel.y + (kTabH - (font.ascent() - font.descent())) / 2.0f),
                    strip, theme::kInk);
                for (int i = 0; i < 3; ++i) {
                    const RectPx r = snapButton(panel, i);
                    const bool on = (roll.snapIndex == i);
                    paint.fill(r, strip, on ? theme::kInk : theme::kPaper);
                    paint.outline(r, strip, theme::kInk);
                    words.centred(snapLabel(i), r, strip, on ? theme::kPaper : theme::kInk);
                }
            }


            if (toggleFits(panel)) {
                const RectPx tr = toggleButton(panel);
                paint.fill(tr, strip, state.collapsed ? kTabIdle : theme::kPaper);
                paint.outline(tr, strip, theme::kInk);
                // Arrow points where the panel goes: down to tuck it away, up to bring it back.
                drawChevronIcon(b, tr, viewportW, viewportH,
                                state.collapsed ? ChevronDir::Up : ChevronDir::Down, theme::kInk);
            }
        });
}

} // namespace aura::ui

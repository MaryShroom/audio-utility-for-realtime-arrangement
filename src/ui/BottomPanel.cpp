#include "ui/BottomPanel.hpp"
#include "ui/FloatResize.hpp"
#include "ui/Icons.hpp"
#include "ui/PaintKit.hpp"

#include <algorithm>
#include <cmath>

namespace aura::ui {
namespace {

using namespace paintkit;

constexpr float kTabGap = 4.0f;
constexpr float kToggleBtnW = 24.0f;
constexpr float kSnapBtnW = 40.0f;
constexpr float kSnapGap = 4.0f;
constexpr float kOsBtnW = 24.0f;      // the "own OS window" button, left of the pop-out button
constexpr float kFloatBtnW = 24.0f;   // the pop-out button in the docked tab strip, the dock button in the title bar
constexpr float kIconPx = 16.0f;      // the icons are baked at this size: draw them 1:1
constexpr float kRightPad = 6.0f;
constexpr float kSnapLabelGap = 8.0f;

using Tab = BottomPanelState::Tab;

float tabWidth(Tab t) noexcept { return t == Tab::Mixer ? 84.0f : t == Tab::Fx ? 60.0f : 104.0f; }
const char* tabName(Tab t) noexcept { return t == Tab::Mixer ? "MIXER" : t == Tab::Fx ? "FX" : "PIANO ROLL"; }

// The pop-out and own-window buttons are for the tabs that can leave the strip: not for FX.
bool popButtons(const BottomPanelState& state) noexcept { return BottomPanelState::canFloat(state.tab); }
float popWidth(const BottomPanelState& state) noexcept {
    return popButtons(state) ? (kFloatBtnW + kSnapGap + kOsBtnW) : 0.0f;
}

// Docked tab buttons sit side by side, left to right, in the same order always. A tab that is
// floating has no button here.
float tabsWidth(const BottomPanelState& state) noexcept {
    float w = 0.0f;
    for (int i = 0; i < BottomPanelState::kStripCount; ++i) {
        const Tab t = BottomPanelState::tabAt(i);
        if (state.isFloating(t)) continue;
        if (w > 0.0f) w += kTabGap;
        w += tabWidth(t);
    }
    return w;
}

RectPx tabRect(RectPx panel, const BottomPanelState& state, Tab tab) noexcept {
    float x = panel.x;
    for (int i = 0; i < BottomPanelState::kStripCount; ++i) {
        const Tab t = BottomPanelState::tabAt(i);
        if (state.isFloating(t)) continue;
        if (t == tab) return RectPx{x, panel.y, tabWidth(t), BottomPanel::kTabH};
        x += tabWidth(t) + kTabGap;
    }
    return RectPx{};
}

// The collapse arrow and the pop-out button sit at the right end of the docked strip.
bool toggleFits(RectPx panel, const BottomPanelState& state) noexcept {
    return panel.w >= (tabsWidth(state) + kToggleBtnW + kSnapGap + popWidth(state) + kRightPad + 16.0f);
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

RectPx osButton(RectPx panel) noexcept {
    const RectPx f = floatButton(panel);
    return RectPx{f.x - kSnapGap - kOsBtnW, panel.y, kOsBtnW, BottomPanel::kTabH};
}

float reservedRight(RectPx panel, const BottomPanelState& state) noexcept {
    return toggleFits(panel, state) ? (kToggleBtnW + kSnapGap + popWidth(state) + kSnapGap) : 0.0f;
}

// Snap buttons exist only if the strip is wide enough for tabs, toggle, and buttons.
bool snapFits(RectPx panel, const BottomPanelState& state) noexcept {
    if (state.collapsed) return false;
    const float need = tabsWidth(state) + kTabGap + 3.0f * kSnapBtnW + 2.0f * kSnapGap +
                       reservedRight(panel, state) + kRightPad + 70.0f;
    return panel.w >= need;
}

// `reserved`: width taken at the right end of the strip by other buttons (none in a floating strip).
RectPx snapButton(RectPx panel, int i, float reserved) noexcept {
    const float total = 3.0f * kSnapBtnW + 2.0f * kSnapGap;
    const float startX = panel.x + panel.w - kRightPad - reserved - total;
    return RectPx{startX + static_cast<float>(i) * (kSnapBtnW + kSnapGap), panel.y, kSnapBtnW, BottomPanel::kTabH};
}

// A floating piano roll has the SNAP buttons in a strip of its own (it has no tab strip).
bool floatSnapFits(RectPx strip, float reserved = 0.0f) noexcept {
    return strip.w >= 3.0f * kSnapBtnW + 2.0f * kSnapGap + kRightPad + 70.0f + reserved;
}

RectPx dockButton(RectPx frame) noexcept {
    return RectPx{frame.x + frame.w - kFloatBtnW - 3.0f, frame.y + 1.0f, kFloatBtnW, BottomPanel::kFloatTitleH - 2.0f};
}

// The "own OS window" button on a floating panel's title bar, left of the dock button.
RectPx osTitleButton(RectPx frame) noexcept {
    const RectPx d = dockButton(frame);
    return RectPx{d.x - 3.0f - kOsBtnW, d.y, kOsBtnW, d.h};
}

const char* snapLabel(int i) noexcept {
    switch (i) {
        case 0: return "1/4";
        case 1: return "1/8";
        default: return "1/16";
    }
}

} // namespace

namespace {

float defaultFloatW(Tab t) noexcept { return t == Tab::Mixer ? 600.0f : 700.0f; }
float defaultFloatH(Tab t) noexcept { return t == Tab::Mixer ? 290.0f : 340.0f; }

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

    state.keepDockedTabValid();

    // A tab button held down and dragged away pops that tab out, with its title bar under the mouse.
    if (state.pressedTab >= 0) {
        if (!mouse.leftDown) {
            state.pressedTab = -1;
        } else {
            const float dx = mouse.x - state.pressX;
            const float dy = mouse.y - state.pressY;
            if (dx * dx + dy * dy >= kDragOutPx * kDragOutPx) {
                const Tab t = BottomPanelState::tabAt(state.pressedTab);
                state.pressedTab = -1;
                if (!BottomPanelState::canFloat(t)) return;   // the FX tab stays in the strip
                BottomPanelState::Floater& f = state.floater(t);
                if (!(f.rect.w > 0.0f) || !(f.rect.h > 0.0f)) {
                    f.rect.w = defaultFloatW(t);
                    f.rect.h = defaultFloatH(t);
                }
                f.rect.x = mouse.x - f.rect.w * 0.5f;
                f.rect.y = mouse.y - kFloatTitleH * 0.5f;
                state.popOut(t);
                state.collapsed = state.pressWasCollapsed;   // the press unfolded it; popping out keeps the old state
                f.drag = BottomPanelState::FloatDrag::Move;
                f.dragStartX = mouse.x;
                f.dragStartY = mouse.y;
                f.dragStartRect = f.rect;
                return;
            }
        }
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

    if (toggleFits(panel, state) && pointInRect(toggleButton(panel), mouse.x, mouse.y)) {
        state.collapsed = !state.collapsed;
        return;
    }

    if (toggleFits(panel, state) && popButtons(state) && pointInRect(floatButton(panel), mouse.x, mouse.y)) {
        state.popOut(state.tab);   // pops out where it was last, or near the bottom the first time
        return;
    }

    if (toggleFits(panel, state) && popButtons(state) && pointInRect(osButton(panel), mouse.x, mouse.y)) {
        state.windowRequested = true;   // UiMain decides what the shown tab can do
        return;
    }

    for (int i = 0; i < BottomPanelState::kStripCount; ++i) {
        const Tab t = BottomPanelState::tabAt(i);
        if (state.isFloating(t) || !pointInRect(tabRect(panel, state, t), mouse.x, mouse.y)) continue;
        state.tab = t;
        state.pressWasCollapsed = state.collapsed;
        state.collapsed = false;
        state.pressedTab = i;
        state.pressX = mouse.x;
        state.pressY = mouse.y;
        return;
    }

    if (state.tab == Tab::PianoRoll && snapFits(panel, state)) {
        for (int i = 0; i < 3; ++i) {
            if (pointInRect(snapButton(panel, i, reservedRight(panel, state)), mouse.x, mouse.y)) {
                roll.snapIndex = static_cast<std::uint8_t>(i);
                return;
            }
        }
    }
}

RectPx BottomPanel::floatingRect(const BottomPanelState& state, Tab tab, int viewportW, int viewportH) noexcept {
    const float vw = static_cast<float>(std::max(1, viewportW));
    const float vh = static_cast<float>(std::max(1, viewportH));
    RectPx r = state.floater(tab).rect;
    if (!(r.w > 0.0f) || !(r.h > 0.0f)) {   // first time (or not a number): near the old bottom spot
        const float step = 30.0f * static_cast<float>(BottomPanelState::index(tab));   // the panels do not start on top of each other
        r.w = std::min(defaultFloatW(tab), vw - 16.0f);
        r.h = std::min(defaultFloatH(tab), vh - 16.0f);
        r.x = (vw - r.w) * 0.5f + step;
        r.y = vh - r.h - 16.0f - step;
    }
    r.w = std::clamp(r.w, std::min(kFloatMinW, vw), vw);
    r.h = std::clamp(r.h, std::min(kFloatMinH, vh), vh);
    r.x = std::clamp(r.x, 0.0f, vw - r.w);
    r.y = std::clamp(r.y, 0.0f, vh - r.h);
    return RectPx{std::floor(r.x), std::floor(r.y), std::floor(r.w), std::floor(r.h)};
}

RectPx BottomPanel::floatingBodyRect(RectPx inner, Tab tab) noexcept {
    return tab == Tab::PianoRoll ? contentRect(inner) : inner;
}

void BottomPanel::updateSnapStrip(PianoRollState& roll, const MouseInputState& mouse, RectPx strip,
                                  float reserved) noexcept {
    if (!mouse.leftPressed || !floatSnapFits(strip, reserved)) return;
    for (int i = 0; i < 3; ++i) {
        if (pointInRect(snapButton(strip, i, reserved), mouse.x, mouse.y)) {
            roll.snapIndex = static_cast<std::uint8_t>(i);
            return;
        }
    }
}

void BottomPanel::renderSnapStrip(
    QuadBatch& batch,
    const PianoRollState& roll,
    const FontAtlas& font,
    std::vector<GlyphQuadPx>& glyphScratch,
    RectPx strip,
    int viewportW,
    int viewportH,
    ScissorGuard::GlEnableFn glEnableFn,
    ScissorGuard::GlDisableFn glDisableFn,
    ScissorGuard::GlScissorFn glScissorFn,
    float reserved
) const noexcept {
    if (viewportW <= 0 || viewportH <= 0 || strip.w <= 0.0f || !floatSnapFits(strip, reserved)) return;
    drawClippedRegion(
        batch, strip, viewportW, viewportH, glEnableFn, glDisableFn, glScissorFn,
        [&](QuadBatch& b) noexcept {
            const Painter paint{b, viewportW, viewportH};
            const TextPainter words{paint, font, glyphScratch};
            const RectPx first = snapButton(strip, 0, reserved);
            const float labelW = font.measureTextWidth("SNAP");
            words.text(
                "SNAP", std::floor(first.x - kSnapLabelGap - labelW),
                std::floor(strip.y + (kTabH - (font.ascent() - font.descent())) / 2.0f),
                strip, theme::kInk);
            for (int i = 0; i < 3; ++i) {
                const RectPx r = snapButton(strip, i, reserved);
                const bool on = (roll.snapIndex == i);
                paint.fill(r, strip, on ? theme::kInk : theme::kPaper);
                paint.outline(r, strip, theme::kInk);
                words.centred(snapLabel(i), r, strip, on ? theme::kPaper : theme::kInk);
            }
        });
}

RectPx BottomPanel::osPinButton(RectPx strip) noexcept {
    return RectPx{strip.x + strip.w - kRightPad - kOsPinW, strip.y, kOsPinW, kTabH};
}

float BottomPanel::osPinReserved() noexcept {
    return kOsPinW + kSnapGap;
}

bool BottomPanel::osPinClicked(const MouseInputState& mouse, RectPx strip) noexcept {
    return mouse.leftPressed && strip.w >= kOsPinW + 2.0f * kRightPad &&
           pointInRect(osPinButton(strip), mouse.x, mouse.y);
}

// Filled when the window is pinned, like the SNAP buttons.
void BottomPanel::renderOsPin(QuadBatch& batch, const IconAtlas& icons, RectPx strip, bool pinned,
                              int viewportW, int viewportH) noexcept {
    if (viewportW <= 0 || viewportH <= 0 || strip.w < kOsPinW + 2.0f * kRightPad) return;
    const Painter paint{batch, viewportW, viewportH};
    const RectPx r = osPinButton(strip);
    paint.fill(r, strip, pinned ? theme::kInk : theme::kPaper);
    paint.outline(r, strip, theme::kInk);
    icons.drawInSlot(batch, IconId::Pin, r, viewportW, viewportH, pinned ? theme::kPaper : theme::kInk);
}

bool BottomPanel::updateFloating(
    BottomPanelState& state,
    Tab tab,
    PianoRollState& roll,
    const MouseInputState& mouse,
    int viewportW,
    int viewportH
) noexcept {
    BottomPanelState::Floater& f = state.floater(tab);
    f.rect = floatingRect(state, tab, viewportW, viewportH);
    const RectPx r = f.rect;

    if (f.drag != BottomPanelState::FloatDrag::None) {
        if (!mouse.leftDown || mouse.leftReleased) {
            f.drag = BottomPanelState::FloatDrag::None;
        } else {
            const float dx = mouse.x - f.dragStartX;
            const float dy = mouse.y - f.dragStartY;
            RectPx n = f.dragStartRect;
            if (f.drag == BottomPanelState::FloatDrag::Move) {
                n.x += dx;
                n.y += dy;
            } else {
                n = floatresize::apply(n, f.edges, dx, dy, kFloatMinW, kFloatMinH,
                                       static_cast<float>(viewportW), static_cast<float>(viewportH));
            }
            f.rect = n;
            f.rect = floatingRect(state, tab, viewportW, viewportH);
        }
        return true;   // the release frame still belongs to the drag
    }

    if (!mouse.leftPressed) return false;
    // SDL counts a "double click" for any two quick presses near each other. Docking needs both on the title bar.
    const bool titleArmed = f.lastPressOnTitle;
    f.lastPressOnTitle = false;
    if (!pointInRect(r, mouse.x, mouse.y)) return false;
    state.floatTop = tab;   // a click brings the panel to the front

    if (pointInRect(dockButton(r), mouse.x, mouse.y)) {
        state.dock(tab);
        return true;
    }
    if (pointInRect(osTitleButton(r), mouse.x, mouse.y)) {
        state.windowTab = BottomPanelState::index(tab);   // UiMain opens the window
        return true;
    }

    const std::uint8_t edges = floatresize::edgesAt(r, kFloatEdge, mouse.x, mouse.y);
    if (edges != 0) {   // an edge or corner, also along the title bar
        f.drag = BottomPanelState::FloatDrag::Resize;
        f.edges = edges;
    } else if (pointInRect(RectPx{r.x, r.y, r.w, kFloatTitleH}, mouse.x, mouse.y)) {
        f.lastPressOnTitle = true;
        if (mouse.leftDoubleClicked && titleArmed) {
            state.dock(tab);
            return true;
        }
        f.drag = BottomPanelState::FloatDrag::Move;
    } else {
        // The SNAP strip of a floating piano roll. (The body is the widget's own business.)
        if (tab == Tab::PianoRoll) {
            const RectPx strip = floatingStripRect(floatingInnerRect(r));
            if (floatSnapFits(strip)) {
                for (int i = 0; i < 3; ++i) {
                    if (pointInRect(snapButton(strip, i, 0.0f), mouse.x, mouse.y)) {
                        roll.snapIndex = static_cast<std::uint8_t>(i);
                        break;
                    }
                }
            }
        }
        return false;
    }
    f.dragStartX = mouse.x;
    f.dragStartY = mouse.y;
    f.dragStartRect = r;
    return true;
}

void BottomPanel::renderFloatingFrame(
    QuadBatch& batch,
    const BottomPanelState& state,
    Tab tab,
    const PianoRollState& roll,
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
            const bool dragging = state.floater(tab).drag == BottomPanelState::FloatDrag::Move;
            paint.fill(title, region, theme::kInk);
            words.text(tabName(tab), frame.x + 8.0f,
                       std::floor(title.y + (kFloatTitleH - (font.ascent() - font.descent())) / 2.0f),
                       region, theme::kPaper);

            const RectPx dock = dockButton(frame);
            paint.fill(dock, region, dragging ? theme::kShade : theme::kPaper);
            paint.outline(dock, region, theme::kPaper);
            icons.drawInSlot(b, IconId::DockIn, dock, viewportW, viewportH,
                               dragging ? theme::kPaper : theme::kInk);

            const RectPx osb = osTitleButton(frame);
            paint.fill(osb, region, dragging ? theme::kShade : theme::kPaper);
            paint.outline(osb, region, theme::kPaper);
            icons.drawInSlot(b, IconId::PopOut, osb, viewportW, viewportH,
                             dragging ? theme::kPaper : theme::kInk);

            // The piano roll's SNAP buttons, in a strip under the title bar.
            if (tab == Tab::PianoRoll) {
                const RectPx strip = floatingStripRect(floatingInnerRect(frame));
                if (floatSnapFits(strip)) {
                    const RectPx first = snapButton(strip, 0, 0.0f);
                    const float labelW = font.measureTextWidth("SNAP");
                    words.text(
                        "SNAP", std::floor(first.x - kSnapLabelGap - labelW),
                        std::floor(strip.y + (kTabH - (font.ascent() - font.descent())) / 2.0f),
                        region, theme::kInk);
                    for (int i = 0; i < 3; ++i) {
                        const RectPx r = snapButton(strip, i, 0.0f);
                        const bool on = (roll.snapIndex == i);
                        paint.fill(r, region, on ? theme::kInk : theme::kPaper);
                        paint.outline(r, region, theme::kInk);
                        words.centred(snapLabel(i), r, region, on ? theme::kPaper : theme::kInk);
                    }
                }
            }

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

            const bool rollActive = (state.tab == Tab::PianoRoll);
            for (int i = 0; i < BottomPanelState::kStripCount; ++i) {
                const Tab t = BottomPanelState::tabAt(i);
                if (state.isFloating(t)) continue;
                const bool active = !state.collapsed && state.tab == t;
                const RectPx r = tabRect(panel, state, t);
                paint.fill(r, strip, active ? theme::kInk : theme::kPaper);
                paint.outline(r, strip, theme::kInk);
                words.centred(tabName(t), r, strip, active ? theme::kPaper : theme::kInk);
            }

            if (snapFits(panel, state) && rollActive) {
                const float reserved = reservedRight(panel, state);
                const RectPx first = snapButton(panel, 0, reserved);
                const float labelW = font.measureTextWidth("SNAP");
                words.text(
                    "SNAP", std::floor(first.x - kSnapLabelGap - labelW),
                    std::floor(panel.y + (kTabH - (font.ascent() - font.descent())) / 2.0f),
                    strip, theme::kInk);
                for (int i = 0; i < 3; ++i) {
                    const RectPx r = snapButton(panel, i, reserved);
                    const bool on = (roll.snapIndex == i);
                    paint.fill(r, strip, on ? theme::kInk : theme::kPaper);
                    paint.outline(r, strip, theme::kInk);
                    words.centred(snapLabel(i), r, strip, on ? theme::kPaper : theme::kInk);
                }
            }


            if (toggleFits(panel, state)) {
                if (popButtons(state)) {
                    const RectPx orr = osButton(panel);
                    paint.fill(orr, strip, theme::kPaper);
                    paint.outline(orr, strip, theme::kInk);
                    icons.drawInSlot(b, IconId::PopOut, orr, viewportW, viewportH, theme::kInk);

                    const RectPx fr = floatButton(panel);
                    paint.fill(fr, strip, theme::kPaper);
                    paint.outline(fr, strip, theme::kInk);
                    icons.drawInSlot(b, IconId::FloatOut, fr, viewportW, viewportH, theme::kInk);
                }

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

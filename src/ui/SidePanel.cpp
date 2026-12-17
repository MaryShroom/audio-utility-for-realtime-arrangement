#include "ui/SidePanel.hpp"
#include "ui/FloatResize.hpp"
#include "ui/Icons.hpp"
#include "ui/PaintKit.hpp"

#include <algorithm>
#include <cmath>

namespace aura::ui {

namespace {

using namespace paintkit;

constexpr float kToggleBtnW = 20.0f;
constexpr float kIconPx = 16.0f;   // the icons are baked at this size: draw them 1:1
constexpr float kRightPad = 4.0f;
constexpr float kLeftPad = 6.0f;
constexpr ColorRgb kHeaderIdle{0.86f, 0.86f, 0.85f};

bool toggleFits(RectPx panel) noexcept {
    return panel.w >= (kToggleBtnW + 2.0f * kRightPad);
}

RectPx toggleButton(RectPx panel) noexcept {
    return RectPx{
        panel.x + panel.w - kRightPad - kToggleBtnW,
        panel.y + 2.0f,
        kToggleBtnW,
        SidePanel::kHeaderH - 4.0f
    };
}

// The pop-out button sits left of the collapse arrow, when the header is wide enough for it and
// still leaves room for the title.
bool floatFits(RectPx panel) noexcept {
    return panel.w >= (2.0f * kRightPad + 2.0f * kToggleBtnW + 2.0f + 60.0f);
}

RectPx floatButton(RectPx panel) noexcept {
    const RectPx t = toggleButton(panel);
    return RectPx{t.x - 2.0f - kToggleBtnW, t.y, kToggleBtnW, t.h};
}

// A folded panel is a narrow strip, drawn like the folded bottom panel: paper, outlined, with its
// buttons in a column from the top: expand, then pop out.
constexpr float kStripBtnH = 18.0f;
constexpr float kStripPad = 3.0f;

RectPx stripToggle(RectPx panel) noexcept {
    const float w = std::min(kToggleBtnW, std::max(0.0f, panel.w - 2.0f * kStripPad));
    return RectPx{std::floor(panel.x + (panel.w - w) * 0.5f), panel.y + kStripPad, w, kStripBtnH};
}

RectPx stripFloat(RectPx panel) noexcept {
    const RectPx t = stripToggle(panel);
    return RectPx{t.x, t.y + kStripBtnH + kStripPad, t.w, kStripBtnH};
}

bool stripFloatFits(RectPx panel) noexcept {
    return panel.w >= kToggleBtnW + 2.0f * kStripPad && panel.h >= 2.0f * (kStripBtnH + kStripPad) + kStripPad;
}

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

constexpr float kFloatBtnW = 24.0f;

RectPx dockButton(RectPx frame) noexcept {
    return RectPx{frame.x + frame.w - kFloatBtnW - 3.0f, frame.y + 1.0f, kFloatBtnW, SidePanel::kFloatTitleH - 2.0f};
}

} // namespace

void SidePanel::update(
    SidePanelState& state,
    const MouseInputState& mouse,
    RectPx panel,
    RectPx resizeHandle,
    float minPanelW,
    float maxPanelW
) noexcept {
    if (state.resizing) {
        if (!mouse.leftDown || mouse.leftReleased) {
            state.resizing = false;
        } else {
            // Dragging the handle rightward increases width (deltaX = mouse.x - resizeStartX),
            // or leftward for a right-side handle (deltaX = resizeStartX - mouse.x).
            const float rawDelta = mouse.x - state.resizeStartX;
            const float signedDelta = (panel.x <= resizeHandle.x) ? rawDelta : -rawDelta;
            const float lo = (minPanelW > 0.0f) ? minPanelW : kHeaderH;
            const float hi = (maxPanelW >= lo) ? maxPanelW : 100000.0f;
            state.customWidthPx = std::clamp(state.resizeStartWidth + signedDelta, lo, hi);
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
        state.resizeStartX = mouse.x;
        state.resizeStartWidth = panel.w;
        return;
    }

    if (state.collapsed) {   // the folded strip: expand, or pop out (it stays folded when it is docked again)
        if (pointInRect(stripToggle(panel), mouse.x, mouse.y)) {
            state.collapsed = false;
        } else if (stripFloatFits(panel) && pointInRect(stripFloat(panel), mouse.x, mouse.y)) {
            state.floating = true;
        }
        return;
    }

    if (toggleFits(panel) && pointInRect(toggleButton(panel), mouse.x, mouse.y)) {
        state.collapsed = !state.collapsed;
        return;
    }

    if (!state.collapsed && floatFits(panel) && pointInRect(floatButton(panel), mouse.x, mouse.y)) {
        state.floating = true;   // pops out where it was last, or near its own side the first time
        return;
    }
}

RectPx SidePanel::floatingRect(const SidePanelState& state, Side side, int viewportW, int viewportH) noexcept {
    const float vw = static_cast<float>(std::max(1, viewportW));
    const float vh = static_cast<float>(std::max(1, viewportH));
    RectPx r = state.floatRect;
    if (!(r.w > 0.0f) || !(r.h > 0.0f)) {   // first time (or not a number): near its own side, under the transport
        r.w = std::min(220.0f, vw - 16.0f);
        r.h = std::min(300.0f, vh - 90.0f);
        r.x = (side == Side::Left) ? 16.0f : vw - r.w - 16.0f;
        r.y = 76.0f;
    }
    r.w = std::clamp(r.w, std::min(kFloatMinW, vw), vw);
    r.h = std::clamp(r.h, std::min(kFloatMinH, vh), vh);
    r.x = std::clamp(r.x, 0.0f, vw - r.w);
    r.y = std::clamp(r.y, 0.0f, vh - r.h);
    return RectPx{std::floor(r.x), std::floor(r.y), std::floor(r.w), std::floor(r.h)};
}

bool SidePanel::updateFloating(
    SidePanelState& state,
    Side side,
    const MouseInputState& mouse,
    int viewportW,
    int viewportH
) noexcept {
    state.floatRect = floatingRect(state, side, viewportW, viewportH);
    const RectPx r = state.floatRect;

    if (state.floatDrag != SidePanelState::FloatDrag::None) {
        if (!mouse.leftDown || mouse.leftReleased) {
            state.floatDrag = SidePanelState::FloatDrag::None;
        } else {
            const float dx = mouse.x - state.floatDragStartX;
            const float dy = mouse.y - state.floatDragStartY;
            RectPx n = state.floatDragStartRect;
            if (state.floatDrag == SidePanelState::FloatDrag::Move) {
                n.x += dx;
                n.y += dy;
            } else {
                n = floatresize::apply(n, state.floatEdges, dx, dy, kFloatMinW, kFloatMinH,
                                       static_cast<float>(viewportW), static_cast<float>(viewportH));
            }
            state.floatRect = n;
            state.floatRect = floatingRect(state, side, viewportW, viewportH);
        }
        return true;   // the release frame still belongs to the drag
    }

    if (!mouse.leftPressed) return false;
    // SDL counts a "double click" for any two quick presses near each other. Docking needs both on the title bar.
    const bool titleArmed = state.lastPressOnTitle;
    state.lastPressOnTitle = false;
    if (!pointInRect(r, mouse.x, mouse.y)) return false;

    auto dock = [&]() noexcept { state.floating = false; };

    if (pointInRect(dockButton(r), mouse.x, mouse.y)) {
        dock();
        return true;
    }

    const std::uint8_t edges = floatresize::edgesAt(r, kFloatEdge, mouse.x, mouse.y);
    if (edges != 0) {   // an edge or corner, also along the title bar
        state.floatDrag = SidePanelState::FloatDrag::Resize;
        state.floatEdges = edges;
    } else if (pointInRect(RectPx{r.x, r.y, r.w, kFloatTitleH}, mouse.x, mouse.y)) {
        state.lastPressOnTitle = true;
        if (mouse.leftDoubleClicked && titleArmed) {
            dock();
            return true;
        }
        state.floatDrag = SidePanelState::FloatDrag::Move;
    } else {
        return true;   // the empty body: nothing in it yet, but it must not click through
    }
    state.floatDragStartX = mouse.x;
    state.floatDragStartY = mouse.y;
    state.floatDragStartRect = r;
    return true;
}

void SidePanel::renderFloating(
    QuadBatch& batch,
    const SidePanelState& state,
    const char* title,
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

            const RectPx bar{frame.x, frame.y, frame.w, kFloatTitleH};
            const bool dragging = state.floatDrag == SidePanelState::FloatDrag::Move;
            paint.fill(bar, region, theme::kInk);
            if (title != nullptr && title[0] != '\0') {
                words.text(title, frame.x + 8.0f,
                           std::floor(bar.y + (kFloatTitleH - (font.ascent() - font.descent())) / 2.0f),
                           region, theme::kPaper);
            }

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

void SidePanel::render(
    QuadBatch& batch,
    const SidePanelState& state,
    const char* title,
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
    if (viewportW <= 0 || viewportH <= 0 || panel.w <= 0.0f || panel.h < kHeaderH) return;

    drawClippedRegion(
        batch, panel, viewportW, viewportH, glEnableFn, glDisableFn, glScissorFn,
        [&](QuadBatch& b) noexcept {
        const Painter paint{b, viewportW, viewportH};
        const TextPainter words{paint, font, glyphScratch};

        if (state.collapsed) {
            const RectPx tr = stripToggle(panel);
            paint.fill(tr, panel, theme::kPaper);
            paint.outline(tr, panel, theme::kInk);
            const bool tuckLeft = (side_ == Side::Left) != state.collapsed;
            drawChevronIcon(b, tr, viewportW, viewportH,
                            tuckLeft ? ChevronDir::Left : ChevronDir::Right, theme::kInk);
            if (stripFloatFits(panel)) {
                const RectPx fr = stripFloat(panel);
                paint.fill(fr, panel, theme::kPaper);
                paint.outline(fr, panel, theme::kInk);
                drawIconIn(b, icons, IconId::FloatOut, fr, viewportW, viewportH, theme::kInk);
            }
            return;
        }

        const RectPx header{panel.x, panel.y, panel.w, kHeaderH};
        paint.fill(header, panel, state.collapsed ? kHeaderIdle : theme::kPaper);

        if (toggleFits(panel)) {
            const RectPx tr = toggleButton(panel);
            paint.fill(tr, header, state.collapsed ? kHeaderIdle : theme::kPaper);
            paint.outline(tr, header, theme::kInk);
            // The arrow points where the panel goes: toward its own edge to tuck it away, back
            // toward the middle to bring it out again.
            const bool tuckLeft = (side_ == Side::Left) != state.collapsed;
            drawChevronIcon(b, tr, viewportW, viewportH,
                            tuckLeft ? ChevronDir::Left : ChevronDir::Right, theme::kInk);
        }

        const bool showFloat = !state.collapsed && floatFits(panel);
        if (showFloat) {
            const RectPx fr = floatButton(panel);
            paint.fill(fr, header, theme::kPaper);
            paint.outline(fr, header, theme::kInk);
            drawIconIn(b, icons, IconId::FloatOut, fr, viewportW, viewportH, theme::kInk);
        }

        const float titleRightLimit = showFloat ? (floatButton(panel).x - 4.0f)
            : toggleFits(panel) ? (toggleButton(panel).x - 4.0f)
            : (panel.x + panel.w - kRightPad);
        if (!state.collapsed && title && title[0] != '\0' && (panel.x + kLeftPad + 16.0f) < titleRightLimit) {
            const float lineH = font.ascent() - font.descent();
            const float textY = std::floor(panel.y + (kHeaderH - lineH) * 0.5f);
            words.text(title, std::floor(panel.x + kLeftPad), textY, header, theme::kInk);
        }
    });
}

} // namespace aura::ui

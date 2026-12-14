#include "ui/SidePanel.hpp"
#include "ui/Icons.hpp"
#include "ui/PaintKit.hpp"

#include <algorithm>
#include <cmath>

namespace aura::ui {

namespace {

using namespace paintkit;

constexpr float kToggleBtnW = 20.0f;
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

    if (toggleFits(panel) && pointInRect(toggleButton(panel), mouse.x, mouse.y)) {
        state.collapsed = !state.collapsed;
        return;
    }
}

void SidePanel::render(
    QuadBatch& batch,
    const SidePanelState& state,
    const char* title,
    const FontAtlas& font,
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

        const RectPx header{panel.x, panel.y, panel.w, kHeaderH};
        paint.fill(header, panel, state.collapsed ? kHeaderIdle : theme::kPaper);
        paint.outline(header, panel, theme::kInk);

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

        const float titleRightLimit = toggleFits(panel)
            ? (toggleButton(panel).x - 4.0f)
            : (panel.x + panel.w - kRightPad);
        if (!state.collapsed && title && title[0] != '\0' && (panel.x + kLeftPad + 16.0f) < titleRightLimit) {
            const float lineH = font.ascent() - font.descent();
            const float textY = std::floor(panel.y + (kHeaderH - lineH) * 0.5f);
            words.text(title, std::floor(panel.x + kLeftPad), textY, header, theme::kInk);
        }
    });
}

} // namespace aura::ui

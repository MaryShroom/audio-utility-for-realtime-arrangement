#include "ui/PopupMenu.hpp"
#include "ui/PaintKit.hpp"

#include <algorithm>

namespace aura::ui {

PopupMenu::Geometry PopupMenu::computeGeometry(RectPx anchor, std::size_t itemCount,
                                               int viewportW, int viewportH, bool below) noexcept {
    Geometry g{};
    if (anchor.w <= 0.0f || anchor.h <= 0.0f) return g;
    g.count = std::min(itemCount, kMaxItems);
    if (g.count == 0) return g;

    const float w = std::max(anchor.w, kMinW);
    const float h = static_cast<float>(g.count) * kItemH + 2.0f;
    const float maxX = std::max(4.0f, static_cast<float>(viewportW) - w - 4.0f);
    const float x = std::clamp(anchor.x, 4.0f, maxX);

    // From a button: above it if that fits, otherwise below. From the cursor: the other way round.
    const float vh = static_cast<float>(viewportH);
    const float above = anchor.y - h - 2.0f;
    const float under = anchor.y + anchor.h + 2.0f;
    float y;
    if (below) y = (under + h <= vh - 4.0f) ? under : above;
    else       y = (above >= 4.0f) ? above : under;
    y = std::clamp(y, 4.0f, std::max(4.0f, vh - h - 4.0f));

    g.panel = RectPx{x, y, w, h};
    for (std::size_t i = 0; i < g.count; ++i) {
        g.items[i] = RectPx{x + 1.0f, y + 1.0f + static_cast<float>(i) * kItemH, w - 2.0f, kItemH};
    }
    return g;
}

void PopupMenu::openAt(PopupMenuState& state, float x, float y) noexcept {
    state.open = true;
    state.atCursor = true;
    state.cx = x;
    state.cy = y;
}

RectPx PopupMenu::anchorFor(const PopupMenuState& state, RectPx button) noexcept {
    return state.atCursor ? RectPx{state.cx, state.cy, 1.0f, 1.0f} : button;
}

int PopupMenu::update(PopupMenuState& state, const MouseInputState& mouse, RectPx button,
                      std::span<const PopupMenuItem> items, int viewportW, int viewportH) noexcept {
    const RectPx anchor = anchorFor(state, button);
    if (anchor.w <= 0.0f) {   // nothing to hang the menu from
        state.open = false;
        return -1;
    }
    const auto close = [&state]() noexcept { state.open = false; state.atCursor = false; };
    if (state.open && mouse.deselectPressed) {   // Esc
        close();
        return -1;
    }
    if (!state.open && !mouse.leftPressed) return -1;
    if (state.open && !mouse.leftPressed && !mouse.rightPressed) return -1;

    if (mouse.leftPressed && !state.atCursor && pointInRect(button, mouse.x, mouse.y)) {
        state.open = !state.open;
        return -1;
    }
    if (!state.open) return -1;

    const Geometry g = computeGeometry(anchor, items.size(), viewportW, viewportH, state.atCursor || state.below);
    if (mouse.leftPressed) {
        for (std::size_t i = 0; i < g.count; ++i) {
            if (!pointInRect(g.items[i], mouse.x, mouse.y)) continue;
            if (!items[i].enabled) return -1;   // a greyed item does nothing, the menu stays
            close();
            return static_cast<int>(i);
        }
    }
    if (!pointInRect(g.panel, mouse.x, mouse.y)) close();   // a click of either button outside
    return -1;
}

void PopupMenu::renderButton(QuadBatch& batch, const PopupMenuState& state, const MouseInputState& mouse,
                             const FontAtlas& font, std::vector<GlyphQuadPx>& scratch,
                             const char* label, RectPx anchor, int viewportW, int viewportH) noexcept {
    if (anchor.w <= 0.0f || anchor.h <= 0.0f) return;
    const paintkit::Painter paint{batch, viewportW, viewportH};
    const paintkit::TextPainter text{paint, font, scratch};
    const RectPx screen{0.0f, 0.0f, static_cast<float>(viewportW), static_cast<float>(viewportH)};

    const bool lit = state.open && !state.atCursor;   // not while a right-click menu is open
    ColorRgb fill = lit ? theme::kInk : theme::kPaper;
    if (!lit && pointInRect(anchor, mouse.x, mouse.y)) fill = theme::kGrid;
    paint.fill(anchor, screen, fill);
    paint.outline(anchor, screen, theme::kInk);
    text.centred(label, anchor, screen, lit ? theme::kPaper : theme::kInk);
}

void PopupMenu::render(QuadBatch& batch, const PopupMenuState& state, const MouseInputState& mouse,
                       const FontAtlas& font, std::vector<GlyphQuadPx>& scratch,
                       RectPx button, std::span<const PopupMenuItem> items,
                       int viewportW, int viewportH) noexcept {
    const Geometry g = computeGeometry(anchorFor(state, button), items.size(), viewportW, viewportH,
                                       state.atCursor || state.below);
    if (g.count == 0) return;

    const paintkit::Painter paint{batch, viewportW, viewportH};
    const paintkit::TextPainter text{paint, font, scratch};
    const RectPx screen{0.0f, 0.0f, static_cast<float>(viewportW), static_cast<float>(viewportH)};

    paint.fill(RectPx{g.panel.x + 3.0f, g.panel.y + 3.0f, g.panel.w, g.panel.h}, screen, theme::kSoft);
    paint.fill(g.panel, screen, theme::kPaper);
    paint.outline(g.panel, screen, theme::kInk);

    for (std::size_t i = 0; i < g.count; ++i) {
        const RectPx r = g.items[i];
        const bool hot = items[i].enabled && pointInRect(r, mouse.x, mouse.y);
        if (items[i].separatorAbove && i > 0) paint.hLine(r.x + 4.0f, r.y, r.w - 8.0f, screen, theme::kGrid);
        if (hot) paint.fill(r, screen, theme::kInk);
        const ColorRgb c = hot ? theme::kPaper : (items[i].enabled ? theme::kInk : theme::kShade);
        text.text(items[i].label, r.x + 14.0f, r.y + 3.0f, screen, c);
        if (items[i].checked) {
            paint.fill(RectPx{r.x + 5.0f, r.y + kItemH * 0.5f - 2.0f, 4.0f, 4.0f}, screen, c);
        }
        if (items[i].hasSwatch) {
            const RectPx sw{r.x + r.w - 24.0f, r.y + 4.0f, 16.0f, kItemH - 8.0f};
            paint.fill(sw, screen, items[i].swatch);
            paint.outline(sw, screen, theme::kInk);
        }
    }
}

} // namespace aura::ui

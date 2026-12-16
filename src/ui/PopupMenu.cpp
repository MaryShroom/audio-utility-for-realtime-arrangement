#include "ui/PopupMenu.hpp"
#include "ui/PaintKit.hpp"

#include <algorithm>

namespace aura::ui {

PopupMenu::Geometry PopupMenu::computeGeometry(RectPx anchor, std::size_t itemCount,
                                               int viewportW, int viewportH) noexcept {
    Geometry g{};
    if (anchor.w <= 0.0f || anchor.h <= 0.0f) return g;
    g.count = std::min(itemCount, kMaxItems);
    if (g.count == 0) return g;

    const float w = std::max(anchor.w, kMinW);
    const float h = static_cast<float>(g.count) * kItemH + 2.0f;
    const float maxX = std::max(4.0f, static_cast<float>(viewportW) - w - 4.0f);
    const float x = std::clamp(anchor.x, 4.0f, maxX);

    // Above the anchor if it fits there, otherwise below.
    float y = anchor.y - h - 2.0f;
    if (y < 4.0f) y = std::min(anchor.y + anchor.h + 2.0f,
                               std::max(4.0f, static_cast<float>(viewportH) - h - 4.0f));

    g.panel = RectPx{x, y, w, h};
    for (std::size_t i = 0; i < g.count; ++i) {
        g.items[i] = RectPx{x + 1.0f, y + 1.0f + static_cast<float>(i) * kItemH, w - 2.0f, kItemH};
    }
    return g;
}

int PopupMenu::update(PopupMenuState& state, const MouseInputState& mouse, RectPx anchor,
                      std::span<const PopupMenuItem> items, int viewportW, int viewportH) noexcept {
    if (anchor.w <= 0.0f) {   // nothing to hang the menu from
        state.open = false;
        return -1;
    }
    if (state.open && mouse.deselectPressed) {   // Esc
        state.open = false;
        return -1;
    }
    if (!mouse.leftPressed) return -1;

    if (pointInRect(anchor, mouse.x, mouse.y)) {
        state.open = !state.open;
        return -1;
    }
    if (!state.open) return -1;

    const Geometry g = computeGeometry(anchor, items.size(), viewportW, viewportH);
    for (std::size_t i = 0; i < g.count; ++i) {
        if (!pointInRect(g.items[i], mouse.x, mouse.y)) continue;
        if (!items[i].enabled) return -1;   // a greyed item does nothing, the menu stays
        state.open = false;
        return static_cast<int>(i);
    }
    if (!pointInRect(g.panel, mouse.x, mouse.y)) state.open = false;
    return -1;
}

void PopupMenu::renderButton(QuadBatch& batch, const PopupMenuState& state, const MouseInputState& mouse,
                             const FontAtlas& font, std::vector<GlyphQuadPx>& scratch,
                             const char* label, RectPx anchor, int viewportW, int viewportH) noexcept {
    if (anchor.w <= 0.0f || anchor.h <= 0.0f) return;
    const paintkit::Painter paint{batch, viewportW, viewportH};
    const paintkit::TextPainter text{paint, font, scratch};
    const RectPx screen{0.0f, 0.0f, static_cast<float>(viewportW), static_cast<float>(viewportH)};

    ColorRgb fill = state.open ? theme::kInk : theme::kPaper;
    if (!state.open && pointInRect(anchor, mouse.x, mouse.y)) fill = theme::kGrid;
    paint.fill(anchor, screen, fill);
    paint.outline(anchor, screen, theme::kInk);
    text.centred(label, anchor, screen, state.open ? theme::kPaper : theme::kInk);
}

void PopupMenu::render(QuadBatch& batch, const MouseInputState& mouse,
                       const FontAtlas& font, std::vector<GlyphQuadPx>& scratch,
                       RectPx anchor, std::span<const PopupMenuItem> items,
                       int viewportW, int viewportH) noexcept {
    const Geometry g = computeGeometry(anchor, items.size(), viewportW, viewportH);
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
        if (hot) paint.fill(r, screen, theme::kInk);
        const ColorRgb c = hot ? theme::kPaper : (items[i].enabled ? theme::kInk : theme::kShade);
        text.text(items[i].label, r.x + 10.0f, r.y + 3.0f, screen, c);
    }
}

} // namespace aura::ui

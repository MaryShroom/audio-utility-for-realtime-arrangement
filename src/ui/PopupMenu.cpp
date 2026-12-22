#include "ui/PopupMenu.hpp"
#include "ui/PaintKit.hpp"

#include <algorithm>
#include <cmath>

namespace aura::ui {

namespace {

constexpr float kEdge = 4.0f;       // menus stay this far inside the window
constexpr float kScrollBarW = 3.0f;

// Width a list needs: label, shortcut, and room for the swatch and the submenu arrow.
float contentWidth(std::span<const PopupMenuItem> items, const FontAtlas& font) noexcept {
    float w = 0.0f;
    for (const PopupMenuItem& it : items) {
        float row = 14.0f + 10.0f;
        row += font.measureTextWidth(it.label);
        if (it.shortcut[0] != '\0') row += 24.0f + font.measureTextWidth(it.shortcut);
        if (it.hasSwatch) row += 28.0f;
        if (!it.children.empty()) row += 16.0f;
        w = std::max(w, row);
    }
    return w;
}

bool hasSubmenu(const PopupMenuItem& it) noexcept { return it.enabled && !it.children.empty(); }

// The next enabled item from `from` in direction dir (+1 / -1), wrapping. -1 if there is none.
int nextEnabled(std::span<const PopupMenuItem> items, int from, int dir) noexcept {
    const int n = static_cast<int>(items.size());
    if (n == 0) return -1;
    int i = from;
    for (int step = 0; step < n; ++step) {
        i = (i + dir + n) % n;
        if (from < 0 && dir < 0 && step == 0) i = n - 1;   // Up with nothing highlighted: the last one
        if (items[static_cast<std::size_t>(i)].enabled) return i;
    }
    return -1;
}

RectPx inner(RectPx panel) noexcept { return RectPx{panel.x + 1.0f, panel.y + 1.0f, panel.w - 2.0f, panel.h - 2.0f}; }

// Row under a point in list d, or -1.
int rowAt(const PopupMenu::Layout& L, int d, float x, float y) noexcept {
    const RectPx in = inner(L.panel[static_cast<std::size_t>(d)]);
    if (!pointInRect(in, x, y)) return -1;
    const float rel = y - in.y + L.scroll[static_cast<std::size_t>(d)];
    const int i = static_cast<int>(std::floor(rel / PopupMenu::kItemH));
    return (i >= 0 && i < static_cast<int>(L.items[static_cast<std::size_t>(d)].size())) ? i : -1;
}

// Cut the list back to depth `keep`: lists deeper than that forget their state.
void closeBelow(PopupMenuState& s, int keep) noexcept {
    for (int d = keep; d < PopupMenuState::kMaxDepth; ++d) {
        if (d > keep) s.level[static_cast<std::size_t>(d)] = PopupMenuState::Level{};
    }
    s.level[static_cast<std::size_t>(keep)].open = -1;
}

void resetLevels(PopupMenuState& s) noexcept {
    s.level = {};
    s.lastMx = s.lastMy = -1.0f;
}

} // namespace

PopupMenu::Layout PopupMenu::computeLayout(const PopupMenuState& state, RectPx anchor,
                                           std::span<const PopupMenuItem> items,
                                           int viewportW, int viewportH, const FontAtlas& font) noexcept {
    Layout L{};
    if (anchor.w <= 0.0f || anchor.h <= 0.0f || items.empty()) return L;

    const float vw = static_cast<float>(viewportW);
    const float vh = static_cast<float>(viewportH);
    std::span<const PopupMenuItem> cur = items;
    RectPx parentRow{};
    const bool below = state.atCursor || state.below;

    for (int d = 0; d < PopupMenuState::kMaxDepth && !cur.empty(); ++d) {
        const auto di = static_cast<std::size_t>(d);
        const float w = std::max(d == 0 ? std::max(anchor.w, kMinW) : kMinW, contentWidth(cur, font));
        const float content = static_cast<float>(cur.size()) * kItemH;
        const float h = std::min(content + 2.0f, std::max(kItemH + 2.0f, vh - 2.0f * kEdge));

        RectPx p{};
        if (d == 0) {
            // From a button: above it if that fits, otherwise below. From the cursor: the other way round.
            const float maxX = std::max(kEdge, vw - w - kEdge);
            const float x = std::clamp(anchor.x, kEdge, maxX);
            const float above = anchor.y - h - 2.0f;
            const float under = anchor.y + anchor.h + 2.0f;
            float y;
            if (below) y = (under + h <= vh - kEdge) ? under : above;
            else       y = (above >= kEdge) ? above : under;
            y = std::clamp(y, kEdge, std::max(kEdge, vh - h - kEdge));
            p = RectPx{x, y, w, h};
        } else {
            // To the right of the parent list, level with the item that opened it; to the left if
            // there is no room on the right.
            const RectPx& pp = L.panel[di - 1];
            float x = pp.x + pp.w - 2.0f;
            if (x + w > vw - kEdge) x = pp.x - w + 2.0f;
            x = std::max(kEdge, x);
            const float y = std::clamp(parentRow.y - 1.0f, kEdge, std::max(kEdge, vh - h - kEdge));
            p = RectPx{x, y, w, h};
        }

        L.panel[di] = p;
        L.items[di] = cur;
        L.maxScroll[di] = std::max(0.0f, content - (h - 2.0f));
        L.scroll[di] = std::clamp(state.level[di].scroll, 0.0f, L.maxScroll[di]);
        L.depth = d + 1;

        const int o = state.level[di].open;
        if (o < 0 || o >= static_cast<int>(cur.size()) || !hasSubmenu(cur[static_cast<std::size_t>(o)])) break;
        parentRow = itemRect(L, d, static_cast<std::size_t>(o));
        cur = cur[static_cast<std::size_t>(o)].children;
    }
    return L;
}

RectPx PopupMenu::itemRect(const Layout& layout, int d, std::size_t i) noexcept {
    const auto di = static_cast<std::size_t>(d);
    const RectPx in = inner(layout.panel[di]);
    return RectPx{in.x, in.y + static_cast<float>(i) * kItemH - layout.scroll[di], in.w, kItemH};
}

void PopupMenu::openAt(PopupMenuState& state, float x, float y) noexcept {
    resetLevels(state);
    state.open = true;
    state.atCursor = true;
    state.cx = x;
    state.cy = y;
}

void PopupMenu::close(PopupMenuState& state) noexcept {
    state.open = false;
    state.atCursor = false;
    resetLevels(state);
}

RectPx PopupMenu::anchorFor(const PopupMenuState& state, RectPx button) noexcept {
    return state.atCursor ? RectPx{state.cx, state.cy, 1.0f, 1.0f} : button;
}

int PopupMenu::update(PopupMenuState& state, const MouseInputState& mouse, RectPx button,
                      std::span<const PopupMenuItem> items, int viewportW, int viewportH,
                      const FontAtlas& font) noexcept {
    const RectPx anchor = anchorFor(state, button);
    if (anchor.w <= 0.0f) {   // nothing to hang the menu from
        state.open = false;
        return -1;
    }
    const auto close = [&state]() noexcept { state.open = false; state.atCursor = false; resetLevels(state); };

    // Clicking the button toggles the menu.
    if (mouse.leftPressed && !state.atCursor && pointInRect(button, mouse.x, mouse.y)) {
        state.open = !state.open;
        if (state.open) resetLevels(state);
        return -1;
    }
    if (!state.open) return -1;

    Layout L = computeLayout(state, anchor, items, viewportW, viewportH, font);
    if (L.depth == 0) return -1;
    const auto top = [&L]() noexcept { return L.depth - 1; };   // the list the keys act on: the deepest

    // Esc closes the deepest submenu first, then the menu.
    if (mouse.deselectPressed) {
        if (top() > 0) closeBelow(state, top() - 1);
        else close();
        return -1;
    }

    // Wheel: scrolls the list under the pointer.
    if (mouse.wheelY != 0.0f) {
        for (int d = L.depth - 1; d >= 0; --d) {
            const auto di = static_cast<std::size_t>(d);
            if (!pointInRect(L.panel[di], mouse.x, mouse.y)) continue;
            state.level[di].scroll = std::clamp(L.scroll[di] - mouse.wheelY * kItemH, 0.0f, L.maxScroll[di]);
            break;
        }
        L = computeLayout(state, anchor, items, viewportW, viewportH, font);
    }

    // Mouse hover: highlights the row, and opens or closes submenus. Only when the mouse moved, so
    // keys and a resting pointer do not fight over the highlight.
    const bool moved = mouse.x != state.lastMx || mouse.y != state.lastMy;
    state.lastMx = mouse.x;
    state.lastMy = mouse.y;
    if (moved) {
        for (int d = L.depth - 1; d >= 0; --d) {
            const auto di = static_cast<std::size_t>(d);
            if (!pointInRect(L.panel[di], mouse.x, mouse.y)) continue;
            const int i = rowAt(L, d, mouse.x, mouse.y);
            state.level[di].hot = (i >= 0 && L.items[di][static_cast<std::size_t>(i)].enabled) ? i : -1;
            const int wantOpen = (i >= 0 && hasSubmenu(L.items[di][static_cast<std::size_t>(i)])) ? i : -1;
            if (wantOpen != state.level[di].open) {
                closeBelow(state, d);
                state.level[di].open = wantOpen;
            }
            break;
        }
        L = computeLayout(state, anchor, items, viewportW, viewportH, font);
    }

    // Keys act on the deepest list.
    {
        const int d = top();
        const auto di = static_cast<std::size_t>(d);
        const auto list = L.items[di];
        PopupMenuState::Level& lv = state.level[di];
        const auto openSub = [&](int i) noexcept {
            if (d + 1 >= PopupMenuState::kMaxDepth) return;
            closeBelow(state, d);
            lv.open = i;
            const auto kids = list[static_cast<std::size_t>(i)].children;
            state.level[di + 1].hot = nextEnabled(kids, -1, +1);   // the first enabled item
        };
        if (mouse.menuDown) lv.hot = nextEnabled(list, lv.hot, +1);
        if (mouse.menuUp)   lv.hot = nextEnabled(list, lv.hot, -1);
        if (mouse.menuRight && lv.hot >= 0 && hasSubmenu(list[static_cast<std::size_t>(lv.hot)])) openSub(lv.hot);
        if (mouse.menuLeft && d > 0) closeBelow(state, d - 1);
        if (mouse.menuEnter && lv.hot >= 0) {
            const PopupMenuItem& it = list[static_cast<std::size_t>(lv.hot)];
            if (hasSubmenu(it)) {
                openSub(lv.hot);
            } else if (it.enabled) {
                const int id = it.id >= 0 ? it.id : lv.hot;
                close();
                return id;
            }
        }
        // Keep the highlighted row in view.
        if (lv.hot >= 0 && (mouse.menuDown || mouse.menuUp)) {
            const float rowTop = static_cast<float>(lv.hot) * kItemH;
            const float viewH = L.panel[di].h - 2.0f;
            float s = L.scroll[di];
            if (rowTop < s) s = rowTop;
            if (rowTop + kItemH > s + viewH) s = rowTop + kItemH - viewH;
            lv.scroll = std::clamp(s, 0.0f, L.maxScroll[di]);
        }
        L = computeLayout(state, anchor, items, viewportW, viewportH, font);
    }

    if (mouse.leftPressed || mouse.rightPressed) {
        for (int d = L.depth - 1; d >= 0; --d) {
            const auto di = static_cast<std::size_t>(d);
            if (!pointInRect(L.panel[di], mouse.x, mouse.y)) continue;
            if (!mouse.leftPressed) return -1;   // a right-click inside does nothing
            const int i = rowAt(L, d, mouse.x, mouse.y);
            if (i < 0) return -1;
            const PopupMenuItem& it = L.items[di][static_cast<std::size_t>(i)];
            if (!it.enabled) return -1;   // a greyed item does nothing, the menu stays
            if (hasSubmenu(it)) {         // a click opens it too, for touchpads and the like
                if (state.level[di].open != i) { closeBelow(state, d); state.level[di].open = i; }
                return -1;
            }
            const int id = it.id >= 0 ? it.id : i;
            close();
            return id;
        }
        close();   // a click of either button outside every list
    }
    return -1;
}

void PopupMenu::renderButton(QuadBatch& batch, const PopupMenuState& state, const MouseInputState& mouse,
                             const FontAtlas& font, std::vector<GlyphQuadPx>& scratch,
                             const char* label, RectPx anchor, int viewportW, int viewportH,
                             bool enabled) noexcept {
    if (anchor.w <= 0.0f || anchor.h <= 0.0f) return;
    const paintkit::Painter paint{batch, viewportW, viewportH};
    const paintkit::TextPainter text{paint, font, scratch};
    const RectPx screen{0.0f, 0.0f, static_cast<float>(viewportW), static_cast<float>(viewportH)};

    const bool lit = state.open && !state.atCursor;   // not while a right-click menu is open
    ColorRgb fill = lit ? theme::kInk : theme::kPaper;
    if (!lit && enabled && pointInRect(anchor, mouse.x, mouse.y)) fill = theme::kGrid;
    paint.fill(anchor, screen, fill);
    paint.outline(anchor, screen, enabled ? theme::kInk : theme::kSoft);
    text.centred(label, anchor, screen, !enabled ? theme::kSoft : lit ? theme::kPaper : theme::kInk);
}

void PopupMenu::render(QuadBatch& batch, const PopupMenuState& state, const MouseInputState& /*mouse*/,
                       const FontAtlas& font, std::vector<GlyphQuadPx>& scratch,
                       RectPx button, std::span<const PopupMenuItem> items,
                       int viewportW, int viewportH) noexcept {
    const Layout L = computeLayout(state, anchorFor(state, button), items, viewportW, viewportH, font);
    if (L.depth == 0) return;

    const paintkit::Painter paint{batch, viewportW, viewportH};
    const paintkit::TextPainter text{paint, font, scratch};
    const RectPx screen{0.0f, 0.0f, static_cast<float>(viewportW), static_cast<float>(viewportH)};

    for (int d = 0; d < L.depth; ++d) {
        const auto di = static_cast<std::size_t>(d);
        const RectPx panel = L.panel[di];
        const RectPx clip = inner(panel);   // rows of a scrolled list are cut off here
        const PopupMenuState::Level& lv = state.level[di];

        paint.fill(RectPx{panel.x + 3.0f, panel.y + 3.0f, panel.w, panel.h}, screen, theme::kSoft);
        paint.fill(panel, screen, theme::kPaper);

        for (std::size_t i = 0; i < L.items[di].size(); ++i) {
            const PopupMenuItem& it = L.items[di][i];
            const RectPx r = itemRect(L, d, i);
            if (r.y + r.h <= clip.y || r.y >= clip.y + clip.h) continue;   // scrolled out of view
            const bool hot = it.enabled && lv.hot == static_cast<int>(i);
            const bool parentOfOpen = lv.open == static_cast<int>(i);   // its submenu is showing
            if (it.separatorAbove && i > 0) paint.hLine(r.x + 4.0f, r.y, r.w - 8.0f, clip, theme::kGrid);
            if (hot) paint.fill(r, clip, theme::kInk);
            else if (parentOfOpen) paint.fill(r, clip, theme::kGrid);
            const ColorRgb c = hot ? theme::kPaper : (it.enabled ? theme::kInk : theme::kShade);
            text.text(it.label, r.x + 14.0f, r.y + 3.0f, clip, c);
            if (it.checked) {
                paint.fill(RectPx{r.x + 5.0f, r.y + kItemH * 0.5f - 2.0f, 4.0f, 4.0f}, clip, c);
            }

            float right = r.x + r.w - 10.0f;   // things at the right edge, placed from the right
            if (!it.children.empty()) {        // a small triangle pointing right
                const float cx = right - 4.0f;
                const float cy = r.y + kItemH * 0.5f;
                for (int k = 0; k < 4; ++k) {
                    const float half = 3.0f - static_cast<float>(k);
                    paint.fill(RectPx{cx + static_cast<float>(k), cy - half, 1.0f, half * 2.0f + 1.0f}, clip, c);
                }
                right -= 16.0f;
            }
            if (it.hasSwatch) {
                const RectPx sw{right - 16.0f, r.y + 4.0f, 16.0f, kItemH - 8.0f};
                paint.fill(sw, clip, it.swatch);
                paint.outline(sw, clip, theme::kInk);
                right -= 28.0f;
            }
            if (it.shortcut[0] != '\0') {
                const float sw = font.measureTextWidth(it.shortcut);
                text.text(it.shortcut, right - sw, r.y + 3.0f, clip, hot ? theme::kPaper : theme::kShade);
            }
        }

        if (L.maxScroll[di] > 0.0f) {   // a thin scroll bar at the right edge
            const float track = clip.h;
            const float total = track + L.maxScroll[di];
            const float thumbH = std::max(12.0f, track * track / total);
            const float thumbY = clip.y + (track - thumbH) * (L.scroll[di] / L.maxScroll[di]);
            paint.fill(RectPx{clip.x + clip.w - kScrollBarW, thumbY, kScrollBarW, thumbH}, clip, theme::kShade);
        }
        paint.outline(panel, screen, theme::kInk);
    }
}

} // namespace aura::ui

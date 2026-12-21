#include "ui/OsPopupMenu.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace aura::ui {

bool OsPopupMenu::open(int screenX, int screenY) noexcept {
    close();
    if (!OsWindow::positionIsReliable()) {
        std::fprintf(stderr, "AURA: no menu window: this video driver does not report window positions\n");
        return false;
    }

    // The display holding the point, and its usable area (not under panels and docks).
    const int displays = SDL_GetNumVideoDisplays();
    for (int i = 0; i < displays; ++i) {
        SDL_Rect full{};
        if (SDL_GetDisplayBounds(i, &full) != 0) continue;
        if (screenX < full.x || screenX >= full.x + full.w || screenY < full.y || screenY >= full.y + full.h) continue;
        SDL_Rect area = full;
        if (SDL_GetDisplayUsableBounds(i, &area) != 0 || area.w < 1 || area.h < 1) area = full;
        originX_ = area.x;
        originY_ = area.y;
        displayW_ = area.w;
        displayH_ = area.h;
        break;
    }
    if (displayW_ < 1 || displayH_ < 1) {   // the point is on no display
        std::fprintf(stderr, "AURA: no menu window: the point %d,%d is on no display\n", screenX, screenY);
        return false;
    }

    if (!window_.openPopup(originX_, originY_, 1, 1)) {
        displayW_ = displayH_ = 0;
        std::fprintf(stderr, "AURA: no menu window: could not create the window (or the display is scaled)\n");
        return false;
    }
    anchorX_ = static_cast<float>(std::clamp(screenX - originX_, 0, displayW_ - 1));
    anchorY_ = static_cast<float>(std::clamp(screenY - originY_, 0, displayH_ - 1));
    shown_ = false;
    framesShown_ = 0;
    return true;
}

void OsPopupMenu::close() noexcept {
    if (window_.isOpen()) SDL_CaptureMouse(SDL_FALSE);
    window_.close();
    displayW_ = displayH_ = 0;
    shown_ = false;
}

MouseInputState OsPopupMenu::mouse(const MouseInputState& keys) noexcept {
    // Taken again every frame: the window's own button-up releases it, and it cannot be taken
    // before the window is on screen.
    SDL_CaptureMouse(SDL_TRUE);

    MouseInputState m = window_.mouse();
    int gx = 0;
    int gy = 0;
    SDL_GetGlobalMouseState(&gx, &gy);
    m.x = static_cast<float>(gx - originX_);
    m.y = static_cast<float>(gy - originY_);
    m.menuUp = keys.menuUp;
    m.menuDown = keys.menuDown;
    m.menuLeft = keys.menuLeft;
    m.menuRight = keys.menuRight;
    m.menuEnter = keys.menuEnter;
    m.deselectPressed = keys.deselectPressed;   // Esc
    return m;
}

RectPx OsPopupMenu::boundsOf(const PopupMenu::Layout& layout) noexcept {
    if (layout.depth <= 0) return RectPx{};
    float x0 = layout.panel[0].x;
    float y0 = layout.panel[0].y;
    float x1 = x0;
    float y1 = y0;
    for (int d = 0; d < layout.depth; ++d) {
        const RectPx& p = layout.panel[static_cast<std::size_t>(d)];
        x0 = std::min(x0, p.x);
        y0 = std::min(y0, p.y);
        x1 = std::max(x1, p.x + p.w);
        y1 = std::max(y1, p.y + p.h);
    }
    return RectPx{x0, y0, x1 - x0, y1 - y0};
}

OsPopupMenu::Geometry OsPopupMenu::geometryFor(RectPx box, int displayW, int displayH) noexcept {
    // Whole pixels, inside the display.
    Geometry g;
    g.x = std::clamp(static_cast<int>(std::floor(box.x)), 0, std::max(0, displayW - 1));
    g.y = std::clamp(static_cast<int>(std::floor(box.y)), 0, std::max(0, displayH - 1));
    g.w = std::clamp(static_cast<int>(std::ceil(box.x + box.w)) - g.x, 1, std::max(1, displayW - g.x));
    g.h = std::clamp(static_cast<int>(std::ceil(box.y + box.h)) - g.y, 1, std::max(1, displayH - g.y));
    // GL's origin is the bottom-left corner of the window, hence the y.
    g.vx = -g.x;
    g.vy = -(displayH - (g.y + g.h));
    return g;
}

void OsPopupMenu::render(const PopupMenuState& state, std::span<const PopupMenuItem> items,
                         const FontAtlas& font) noexcept {
    if (!window_.isOpen()) return;
    const PopupMenu::Layout layout = PopupMenu::computeLayout(
        state, PopupMenu::anchorFor(state, RectPx{}), items, displayW_, displayH_, font);
    const RectPx box = boundsOf(layout);
    if (box.w <= 0.0f || box.h <= 0.0f) return;

    const Geometry g = geometryFor(box, displayW_, displayH_);
    window_.setRect(originX_ + g.x, originY_ + g.y, g.w, g.h);
    // A window manager may place the window itself: say so once, to find out why a menu is not where it should be.
    if (shown_ && ++framesShown_ == 5) {
        int ax = 0, ay = 0, aw = 0, ah = 0;
        window_.placement(ax, ay, aw, ah);
        if (ax != originX_ + g.x || ay != originY_ + g.y || aw != g.w || ah != g.h) {
            std::fprintf(stderr, "AURA: menu window asked for %d,%d %dx%d, the window manager gave %d,%d %dx%d\n",
                         originX_ + g.x, originY_ + g.y, g.w, g.h, ax, ay, aw, ah);
        }
    }
    if (!shown_) {
        window_.show();
        shown_ = true;
    }

    // The menu is drawn as if the window were the whole display; the GL viewport is moved so that
    // only the part under the window lands on it.
    window_.beginFrameViewport(theme::kPaper, g.vx, g.vy, displayW_, displayH_);
    window_.batch().begin();
    PopupMenu::render(window_.batch(), state, window_.mouse(), font, window_.glyphScratch(),
                      RectPx{}, items, displayW_, displayH_);
    window_.batch().flush();
    window_.endFrame();
}

} // namespace aura::ui

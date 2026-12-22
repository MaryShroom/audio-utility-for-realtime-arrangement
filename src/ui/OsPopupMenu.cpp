#include "ui/OsPopupMenu.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace aura::ui {

namespace {

// AURA_TRACE_MENU=1 prints what the menu windows do, one line each: if the program hangs, the last
// line says which call it was in.
void trace(const char* what, int a = 0, int b = 0) noexcept {
    static const bool on = std::getenv("AURA_TRACE_MENU") != nullptr;
    if (!on) return;
    std::fprintf(stderr, "AURA menu: %s %d %d\n", what, a, b);
    std::fflush(stderr);
}

} // namespace

int OsPopupMenu::displayAt(int screenX, int screenY) noexcept {
    const int displays = SDL_GetNumVideoDisplays();
    for (int i = 0; i < displays; ++i) {
        SDL_Rect full{};
        if (SDL_GetDisplayBounds(i, &full) != 0) continue;
        if (screenX >= full.x && screenX < full.x + full.w && screenY >= full.y && screenY < full.y + full.h) return i;
    }
    return -1;
}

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

    if (!wins_[0].openPopup(originX_, originY_, 1, 1)) {
        displayW_ = displayH_ = 0;
        std::fprintf(stderr, "AURA: no menu window: could not create the window (or the display is scaled)\n");
        return false;
    }
    anchorX_ = static_cast<float>(std::clamp(screenX - originX_, 0, displayW_ - 1));
    anchorY_ = static_cast<float>(std::clamp(screenY - originY_, 0, displayH_ - 1));
    shown_.fill(false);
    framesShown_ = 0;
    // The button that opened the menu may still be down: that is not a press on the menu.
    const std::uint32_t held = SDL_GetGlobalMouseState(nullptr, nullptr);
    prevLeft_ = (held & SDL_BUTTON_LMASK) != 0;
    prevRight_ = (held & SDL_BUTTON_RMASK) != 0;
    return true;
}

void OsPopupMenu::close() noexcept {
    const bool wasOpen = wins_[0].isOpen();
    if (wasOpen) trace("close");
    if (wins_[0].isOpen()) SDL_CaptureMouse(SDL_FALSE);
    // Last list first: a submenu's window belongs to the one before it, and the window manager may
    // take it down with its parent (then its GL context could not be made current to clean up).
    for (auto it = wins_.rbegin(); it != wins_.rend(); ++it) it->close();
    displayW_ = displayH_ = 0;
    shown_.fill(false);
    if (wasOpen) trace("closed");
}

MouseInputState OsPopupMenu::mouse(const MouseInputState& keys) noexcept {
    // Taken again every frame: the window's own button-up releases it, and it cannot be taken
    // before the window is on screen.
    SDL_CaptureMouse(SDL_TRUE);

    // Buttons and wheel from whichever window got them.
    MouseInputState m{};
    for (const OsWindow& w : wins_) {
        if (!w.isOpen()) continue;
        const MouseInputState& wm = w.mouse();
        m.leftDown = m.leftDown || wm.leftDown;
        m.leftPressed = m.leftPressed || wm.leftPressed;
        m.leftReleased = m.leftReleased || wm.leftReleased;
        m.rightPressed = m.rightPressed || wm.rightPressed;
        m.wheelX += wm.wheelX;
        m.wheelY += wm.wheelY;
    }
    int gx = 0;
    int gy = 0;
    const std::uint32_t buttons = SDL_GetGlobalMouseState(&gx, &gy);
    // Presses also come from the pointer's own state, not only from window events. Under an X11 pointer
    // grab the events can arrive at the main window instead of the menu window, and then the menu would
    // never see its clicks. A press a window already reported is not counted twice.
    const bool left = (buttons & SDL_BUTTON_LMASK) != 0;
    const bool right = (buttons & SDL_BUTTON_RMASK) != 0;
    if (m.leftPressed) prevLeft_ = true;
    if (m.rightPressed) prevRight_ = true;
    if (left && !prevLeft_) m.leftPressed = true;
    if (right && !prevRight_) m.rightPressed = true;
    m.leftDown = m.leftDown || left;
    prevLeft_ = left || m.leftPressed;
    prevRight_ = right || m.rightPressed;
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
    if (!wins_[0].isOpen()) return;
    const PopupMenu::Layout layout = PopupMenu::computeLayout(
        state, PopupMenu::anchorFor(state, RectPx{}), items, displayW_, displayH_, font);

    for (int d = 0; d < PopupMenuState::kMaxDepth; ++d) {
        const auto k = static_cast<std::size_t>(d);
        OsWindow& win = wins_[k];
        if (d >= layout.depth || layout.panel[k].w <= 0.0f || layout.panel[k].h <= 0.0f) {
            if (win.isOpen()) {   // this list is closed: its window goes (destroyed: hiding one waits for the window manager)
                trace("destroy list window", d);
                win.close();
                shown_[k] = false;
            }
            continue;
        }
        if (!win.isOpen()) {
            trace("create list window", d);
            if (!win.openPopup(originX_, originY_, 1, 1)) continue;
        }

        const Geometry g = geometryFor(layout.panel[k], displayW_, displayH_);
        win.setRect(originX_ + g.x, originY_ + g.y, g.w, g.h);
        // A window manager may place the window itself: say so once, to find out why a menu is not where it should be.
        if (d == 0 && shown_[0] && ++framesShown_ == 5) {
            int ax = 0, ay = 0, aw = 0, ah = 0;
            win.placement(ax, ay, aw, ah);
            if (ax != originX_ + g.x || ay != originY_ + g.y || aw != g.w || ah != g.h) {
                std::fprintf(stderr, "AURA: menu window asked for %d,%d %dx%d, the window manager gave %d,%d %dx%d\n",
                             originX_ + g.x, originY_ + g.y, g.w, g.h, ax, ay, aw, ah);
            }
        }
        if (!shown_[k]) {
            trace("show list window", d);
            win.show();
            trace("shown list window", d);
            shown_[k] = true;
        }

        // The menu is drawn as if the window were the whole display; the GL viewport is moved so that
        // only the part under the window lands on it.
        win.beginFrameViewport(theme::kPaper, g.vx, g.vy, displayW_, displayH_);
        win.batch().begin();
        PopupMenu::render(win.batch(), state, win.mouse(), font, win.glyphScratch(),
                          RectPx{}, items, displayW_, displayH_);
        win.batch().flush();
        win.endFrame();
    }
}

} // namespace aura::ui

#pragma once

#include "ui/FontAtlas.hpp"
#include "ui/Layout2D.hpp"
#include "ui/OsWindow.hpp"
#include "ui/PopupMenu.hpp"

#include <SDL2/SDL.h>

#include <array>
#include <span>

namespace aura::ui {

// Shows a PopupMenu in its own borderless OS window, for menus opened from another OS window (the
// mixer): an in-app menu would be cut off at that window's edge. The menu logic is PopupMenu's,
// unchanged. This class only supplies what the menu needs around it:
//   - "display coordinates": the menu lays out inside the usable area of the display it opened on,
//     so the mouse it sees is the screen position minus that area's corner, whichever window the
//     pointer is over;
//   - the pointer is captured while open, so a click anywhere outside the menu still reaches it
//     (and closes it);
//   - one window per open list (the menu, a submenu ...), moved and sized to its list every frame.
// Needs a screen position SDL can read, so not native Wayland: open() returns false there (and when
// the display is scaled) and the caller skips the menu.
//
// Per frame, while open:  mouse(keys) -> PopupMenu::update(...) -> endInput() -> render(...) after the main swap.
class OsPopupMenu {
public:
    // Opens at a screen position (SDL global coordinates). Closes a menu that was open.
    bool open(int screenX, int screenY) noexcept;
    // The display holding a screen point (-1: none).
    [[nodiscard]] static int displayAt(int screenX, int screenY) noexcept;
    void close() noexcept;
    [[nodiscard]] bool isOpen() const noexcept { return wins_[0].isOpen(); }
    bool handleEvent(const SDL_Event& ev) noexcept {
        for (OsWindow& w : wins_) {
            if (w.isOpen() && w.handleEvent(ev)) return true;
        }
        return false;
    }
    [[nodiscard]] bool hadInput() const noexcept {
        for (const OsWindow& w : wins_) {
            if (w.isOpen() && w.hadInput()) return true;
        }
        return false;
    }

    // Where the menu opened, and how big its "screen" is, in display coordinates: what to give
    // PopupMenu::openAt() and as the viewport size to PopupMenu::update().
    [[nodiscard]] float anchorX() const noexcept { return anchorX_; }
    [[nodiscard]] float anchorY() const noexcept { return anchorY_; }
    [[nodiscard]] int displayW() const noexcept { return displayW_; }
    [[nodiscard]] int displayH() const noexcept { return displayH_; }

    // The mouse for PopupMenu::update: position in display coordinates, buttons and wheel from this
    // window, arrow / Enter / Esc flags copied from `keys` (the main window's, where keys arrive).
    [[nodiscard]] MouseInputState mouse(const MouseInputState& keys) noexcept;
    void endInput() noexcept {
        for (OsWindow& w : wins_) {
            if (w.isOpen()) w.endInput();
        }
    }

    // Draws the open lists. `state` and `items` are what update() just used. Leaves the main context current.
    void render(const PopupMenuState& state, std::span<const PopupMenuItem> items, const FontAtlas& font) noexcept;


    // The window for that box: x, y, w, h relative to the display area's corner, and the GL viewport
    // offset (vx, vy; the viewport size is the display's) that puts the box on the window.
    struct Geometry {
        int x{0};
        int y{0};
        int w{1};
        int h{1};
        int vx{0};
        int vy{0};
    };
    [[nodiscard]] static Geometry geometryFor(RectPx box, int displayW, int displayH) noexcept;

private:
    // One window per open list (the menu, its submenu, ...): a window is a rectangle, and one around
    // all the lists would cover what lies between them. All draw the whole menu; each window's
    // viewport shows only its own list.
    std::array<OsWindow, PopupMenuState::kMaxDepth> wins_{};
    std::array<bool, PopupMenuState::kMaxDepth> shown_{};
    int originX_{0};   // screen position of the display area's top-left corner
    int originY_{0};
    int displayW_{0};
    int displayH_{0};
    float anchorX_{0.0f};
    float anchorY_{0.0f};
    int framesShown_{0};   // for the one position check
    // Left / right button as of the last mouse() call, to tell a new press from one held down.
    bool prevLeft_{false};
    bool prevRight_{false};
};

} // namespace aura::ui

#pragma once

#include "ui/FontAtlas.hpp"
#include "ui/Layout2D.hpp"
#include "ui/OsWindow.hpp"
#include "ui/PopupMenu.hpp"

#include <SDL2/SDL.h>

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
//   - the window is moved and sized every frame to the box around the open lists.
// Needs a screen position SDL can read, so not native Wayland: open() returns false there (and when
// the display is scaled) and the caller skips the menu.
//
// Per frame, while open:  mouse(keys) -> PopupMenu::update(...) -> endInput() -> render(...) after the main swap.
class OsPopupMenu {
public:
    // Opens at a screen position (SDL global coordinates). Closes a menu that was open.
    bool open(int screenX, int screenY) noexcept;
    void close() noexcept;
    [[nodiscard]] bool isOpen() const noexcept { return window_.isOpen(); }
    bool handleEvent(const SDL_Event& ev) noexcept { return window_.handleEvent(ev); }
    [[nodiscard]] bool hadInput() const noexcept { return window_.hadInput(); }

    // Where the menu opened, and how big its "screen" is, in display coordinates: what to give
    // PopupMenu::openAt() and as the viewport size to PopupMenu::update().
    [[nodiscard]] float anchorX() const noexcept { return anchorX_; }
    [[nodiscard]] float anchorY() const noexcept { return anchorY_; }
    [[nodiscard]] int displayW() const noexcept { return displayW_; }
    [[nodiscard]] int displayH() const noexcept { return displayH_; }

    // The mouse for PopupMenu::update: position in display coordinates, buttons and wheel from this
    // window, arrow / Enter / Esc flags copied from `keys` (the main window's, where keys arrive).
    [[nodiscard]] MouseInputState mouse(const MouseInputState& keys) noexcept;
    void endInput() noexcept { window_.endInput(); }

    // Draws the open lists. `state` and `items` are what update() just used. Leaves the main context current.
    void render(const PopupMenuState& state, std::span<const PopupMenuItem> items, const FontAtlas& font) noexcept;

    // The box (display coordinates) around the open lists: what the window shows.
    [[nodiscard]] static RectPx boundsOf(const PopupMenu::Layout& layout) noexcept;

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
    OsWindow window_{};
    int originX_{0};   // screen position of the display area's top-left corner
    int originY_{0};
    int displayW_{0};
    int displayH_{0};
    float anchorX_{0.0f};
    float anchorY_{0.0f};
    bool shown_{false};
    int framesShown_{0};   // for the one position check
};

} // namespace aura::ui

#pragma once

#include "ui/AuraTheme.hpp"
#include "ui/Layout2D.hpp"
#include "ui/QuadBatch.hpp"
#include "ui/TextDraw.hpp"

#include <SDL2/SDL.h>

#include <vector>

namespace aura::ui {

// A second real OS window (its own title bar, movable to another monitor) that draws with its own
// OpenGL context SHARING textures with the main window's, so the font and icon atlases are reused.
//
// Life cycle, all on the UI thread:
//   open()         with the main window's GL context current (the normal state in the UI loop)
//   handleEvent()  for each SDL event; UiWindow forwards the ones that belong to another window
//   mouse()        what the widgets inside see (pixel coordinates, one-frame flags)
//   endInput()     after the widgets have read mouse(): clears the one-frame flags
//   beginFrame() / endFrame()   around drawing; they switch to this window's context and back
// Vertex arrays are not shared between contexts, so the window owns its QuadBatch.
class OsWindow {
public:
    OsWindow() = default;
    ~OsWindow() noexcept { close(); }

    OsWindow(const OsWindow&) = delete;
    OsWindow& operator=(const OsWindow&) = delete;

    bool open(const char* title, int x, int y, int width, int height) noexcept;
    // A borderless menu window (hidden until show()). False if it cannot be made, or if the display
    // scales it (drawable size != window size): the caller then uses its in-app menu.
    bool openPopup(int x, int y, int width, int height) noexcept;
    void setRect(int x, int y, int w, int h) noexcept;   // screen position and size, as SDL reports them
    void show() noexcept;
    void hide() noexcept;
    void close() noexcept;

    [[nodiscard]] bool isOpen() const noexcept { return window_ != nullptr && glContext_ != nullptr; }
    [[nodiscard]] Uint32 windowId() const noexcept { return window_ != nullptr ? SDL_GetWindowID(window_) : 0; }
    [[nodiscard]] int drawableWidth() const noexcept { return drawableW_; }
    [[nodiscard]] int drawableHeight() const noexcept { return drawableH_; }

    // Where the window is now (screen position and size, as SDL reports them).
    void placement(int& x, int& y, int& w, int& h) const noexcept;

    // Can SDL place windows and tell where they are? No on native Wayland (the compositor
    // decides, and the position reads as 0, 0), yes on X11 and XWayland.
    [[nodiscard]] static bool positionIsReliable() noexcept;

    // Turns a saved rect into one that is safe to open at: moved and shrunk to lie inside the usable
    // area of the display it mostly overlaps, with room above for the title bar so the window can
    // always be grabbed. False when it overlaps no display (a monitor that is gone): use a default.
    [[nodiscard]] static bool restoreRect(int& x, int& y, int& w, int& h) noexcept;
    // A first-time place for a window of about w x h (w, h are adjusted to fit): with a second
    // display, centred on the display that does not hold `reference` (the main window);
    // with one display, centred horizontally near its bottom.
    static void defaultPlacement(SDL_Window* reference, int& x, int& y, int& w, int& h) noexcept;

    // Keys go to the main window's event loop whichever window has the focus; this tells which one it was,
    // so the widgets in this window can take the editing keys (Delete, Ctrl+C ...).
    [[nodiscard]] bool hasKeyboardFocus() const noexcept { return window_ != nullptr && SDL_GetKeyboardFocus() == window_; }
    void raise() noexcept { if (window_ != nullptr) SDL_RaiseWindow(window_); }

    // Keeps this window above the main window (on a single screen a panel would otherwise vanish behind
    // it as soon as the main window is clicked). SDL cannot do this on native Wayland: there
    // alwaysOnTopWorks() is false, setAlwaysOnTop() does nothing and the pin button is not shown.
    void setAlwaysOnTop(bool on) noexcept;
    [[nodiscard]] bool alwaysOnTop() const noexcept { return alwaysOnTop_; }
    [[nodiscard]] static bool alwaysOnTopWorks() noexcept;

    // True once the user pressed the window's close button. The owner decides what closing means.
    [[nodiscard]] bool closeRequested() const noexcept { return closeRequested_; }

    // Returns true if the event belongs to this window (and was used).
    bool handleEvent(const SDL_Event& ev) noexcept;

    [[nodiscard]] const MouseInputState& mouse() const noexcept { return mouse_; }
    void endInput() noexcept;
    void pollModifiers() noexcept;   // Ctrl / Shift as they are now; call before the widgets read mouse()

    // Draw with this window's context: clears to `clear`, sets the viewport. endFrame() swaps and
    // makes the main window's context current again.
    void beginFrame(ColorRgb clear) noexcept;
    // Same, with the GL viewport given: a popup draws a big virtual screen of which it shows a part.
    void beginFrameViewport(ColorRgb clear, int vx, int vy, int vw, int vh) noexcept;
    void endFrame() noexcept;

    [[nodiscard]] QuadBatch& batch() noexcept { return batch_; }
    [[nodiscard]] std::vector<GlyphQuadPx>& glyphScratch() noexcept { return glyphScratch_; }

    [[nodiscard]] bool hadInput() const noexcept { return hadInput_; }

private:
    bool create(const char* title, int x, int y, int width, int height, Uint32 flags, bool minSize) noexcept;
    void refreshDrawableSize() noexcept;
    void setMouse(int logicalX, int logicalY) noexcept;

    SDL_Window* window_{nullptr};
    SDL_GLContext glContext_{nullptr};
    SDL_Window* parentWindow_{nullptr};
    SDL_GLContext parentContext_{nullptr};
    int logicalW_{0};
    int logicalH_{0};
    int drawableW_{0};
    int drawableH_{0};
    bool closeRequested_{false};
    bool hadInput_{false};
    bool alwaysOnTop_{false};

    MouseInputState mouse_{};
    QuadBatch batch_{};
    std::vector<GlyphQuadPx> glyphScratch_{};
};

} // namespace aura::ui

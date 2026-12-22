#include "ui/OsWindow.hpp"

#include <SDL2/SDL_opengl.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace aura::ui {

bool OsWindow::open(const char* title, int x, int y, int width, int height) noexcept {
    return create(title, x, y, width, height,
                  SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI, true);
}

bool OsWindow::openPopup(int x, int y, int width, int height) noexcept {
    // No title bar, not in the task bar, above other windows, hidden until the owner places it.
    // No ALLOW_HIGHDPI: one drawable pixel is one screen pixel, which the popup menu relies on.
    Uint32 flags = SDL_WINDOW_OPENGL | SDL_WINDOW_BORDERLESS | SDL_WINDOW_SKIP_TASKBAR | SDL_WINDOW_HIDDEN;
#if SDL_VERSION_ATLEAST(2, 0, 9)
    // Experiment: AURA_MENU_PLAIN=1 leaves the "popup menu" hint out (KWin seems to keep such a
    // window on the display most of the main window is on, whatever position is asked for).
    if (std::getenv("AURA_MENU_PLAIN") == nullptr) flags |= SDL_WINDOW_POPUP_MENU;
#endif
#if SDL_VERSION_ATLEAST(2, 0, 16)
    flags |= SDL_WINDOW_ALWAYS_ON_TOP;
#endif
    if (!create("AURA menu", x, y, width, height, flags, false)) return false;
    if (drawableW_ != logicalW_ || drawableH_ != logicalH_) {   // scaled anyway: the owner uses the in-app menu
        close();
        return false;
    }
    return true;
}

void OsWindow::setRect(int x, int y, int w, int h) noexcept {
    if (window_ == nullptr) return;
    int cx = 0, cy = 0, cw = 0, ch = 0;
    SDL_GetWindowPosition(window_, &cx, &cy);
    SDL_GetWindowSize(window_, &cw, &ch);
    if (cw != w || ch != h) SDL_SetWindowSize(window_, w, h);
    if (cx != x || cy != y) SDL_SetWindowPosition(window_, x, y);
}

void OsWindow::hide() noexcept {
    if (window_ != nullptr) SDL_HideWindow(window_);
}

void OsWindow::show() noexcept {
    if (window_ != nullptr) SDL_ShowWindow(window_);
}

bool OsWindow::create(const char* title, int x, int y, int width, int height, Uint32 flags, bool minSize) noexcept {
    close();

    // Whatever is current now is the main window: it is made current again after every frame.
    parentWindow_ = SDL_GL_GetCurrentWindow();
    parentContext_ = SDL_GL_GetCurrentContext();
    if (parentWindow_ == nullptr || parentContext_ == nullptr) return false;

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    window_ = SDL_CreateWindow(title, x, y, width, height, flags);
    if (window_ == nullptr) {
        close();
        return false;
    }
    if (minSize) SDL_SetWindowMinimumSize(window_, 320, 160);

    // Share textures and buffers with the main context (only the new context gets the flag).
    SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1);
    glContext_ = SDL_GL_CreateContext(window_);
    SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0);
    if (glContext_ == nullptr) {
        close();
        return false;
    }

    SDL_GL_MakeCurrent(window_, glContext_);
    SDL_GL_SetSwapInterval(0);   // the main loop paces frames; a second vsync wait would halve its rate
    refreshDrawableSize();
    SDL_GL_MakeCurrent(parentWindow_, parentContext_);

    closeRequested_ = false;
    mouse_ = MouseInputState{};
    return true;
}

void OsWindow::close() noexcept {
    if (window_ != nullptr && glContext_ != nullptr) {
        // Its GL objects are freed in its own context. If that context cannot be made current, the
        // delete calls would hit whatever context is current (the main window's): GL names of vertex
        // arrays are per context, so they would delete the MAIN window's, and it would draw nothing
        // from then on. So then they are skipped; deleting the context frees what it can.
        if (SDL_GL_MakeCurrent(window_, glContext_) == 0) {
            batch_.shutdown();
        } else {
            std::fprintf(stderr, "AURA: OS window GL cleanup skipped (%s)\n", SDL_GetError());
            batch_.forget();
        }
    }
    if (glContext_ != nullptr) {
        SDL_GL_DeleteContext(glContext_);
        glContext_ = nullptr;
    }
    if (window_ != nullptr) {
        if (mouse_.leftDown) SDL_CaptureMouse(SDL_FALSE);
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
    if (parentWindow_ != nullptr && parentContext_ != nullptr) {
        SDL_GL_MakeCurrent(parentWindow_, parentContext_);
    }
    parentWindow_ = nullptr;
    parentContext_ = nullptr;
    drawableW_ = drawableH_ = logicalW_ = logicalH_ = 0;
    closeRequested_ = false;
    mouse_ = MouseInputState{};
    hadInput_ = false;
    alwaysOnTop_ = false;
}

void OsWindow::placement(int& x, int& y, int& w, int& h) const noexcept {
    x = y = w = h = 0;
    if (window_ == nullptr) return;
    SDL_GetWindowPosition(window_, &x, &y);
    SDL_GetWindowSize(window_, &w, &h);
}

bool OsWindow::positionIsReliable() noexcept {
    const char* driver = SDL_GetCurrentVideoDriver();
    return driver == nullptr || std::string_view(driver) != "wayland";
}

bool OsWindow::alwaysOnTopWorks() noexcept {
#if SDL_VERSION_ATLEAST(2, 0, 16)
    const char* driver = SDL_GetCurrentVideoDriver();
    return driver == nullptr || std::string_view(driver) != "wayland";
#else
    return false;
#endif
}

void OsWindow::setAlwaysOnTop(bool on) noexcept {
    if (window_ == nullptr || !alwaysOnTopWorks()) return;
#if SDL_VERSION_ATLEAST(2, 0, 16)
    SDL_SetWindowAlwaysOnTop(window_, on ? SDL_TRUE : SDL_FALSE);
    alwaysOnTop_ = on;
#endif
}

bool OsWindow::restoreRect(int& x, int& y, int& w, int& h) noexcept {
    if (w < 1 || h < 1) return false;
    constexpr int kTitleAllowance = 32;   // the decoration above the client area, which SDL's y does not include
    const int displays = SDL_GetNumVideoDisplays();
    int best = -1;
    long long bestArea = 0;
    for (int i = 0; i < displays; ++i) {
        SDL_Rect b{};
        if (SDL_GetDisplayBounds(i, &b) != 0) continue;
        const int ox = std::min(x + w, b.x + b.w) - std::max(x, b.x);
        const int oy = std::min(y + h, b.y + b.h) - std::max(y, b.y);
        if (ox < 120 || oy < 40) continue;
        if (static_cast<long long>(ox) * oy > bestArea) {
            bestArea = static_cast<long long>(ox) * oy;
            best = i;
        }
    }
    if (best < 0) return false;

    SDL_Rect area{};
    if (SDL_GetDisplayUsableBounds(best, &area) != 0) SDL_GetDisplayBounds(best, &area);
    w = std::clamp(w, 320, std::max(320, area.w));
    h = std::clamp(h, 160, std::max(160, area.h - kTitleAllowance));
    x = std::clamp(x, area.x, std::max(area.x, area.x + area.w - w));
    y = std::clamp(y, area.y + kTitleAllowance, std::max(area.y + kTitleAllowance, area.y + area.h - h));
    return true;
}

void OsWindow::defaultPlacement(SDL_Window* reference, int& x, int& y, int& w, int& h) noexcept {
    const int displays = SDL_GetNumVideoDisplays();
    int own = reference != nullptr ? SDL_GetWindowDisplayIndex(reference) : 0;
    if (own < 0) own = 0;
    int target = own;
    if (displays > 1) target = (own + 1) % displays;   // the other monitor: that is why a panel gets detached

    SDL_Rect area{0, 0, 1280, 720};
    if (SDL_GetDisplayUsableBounds(target, &area) != 0) SDL_GetDisplayBounds(target, &area);
    w = std::clamp(w, 320, std::max(320, area.w - 40));
    h = std::clamp(h, 160, std::max(160, area.h - 80));
    x = area.x + (area.w - w) / 2;
    y = (target != own) ? area.y + (area.h - h) / 2 : area.y + area.h - h - 40;
}

void OsWindow::refreshDrawableSize() noexcept {
    if (window_ == nullptr) return;
    SDL_GetWindowSize(window_, &logicalW_, &logicalH_);
    SDL_GL_GetDrawableSize(window_, &drawableW_, &drawableH_);
}

// SDL reports logical pixels; the widgets work in drawable pixels (they differ on HiDPI).
void OsWindow::setMouse(int logicalX, int logicalY) noexcept {
    const float sx = logicalW_ > 0 ? static_cast<float>(drawableW_) / static_cast<float>(logicalW_) : 1.0f;
    const float sy = logicalH_ > 0 ? static_cast<float>(drawableH_) / static_cast<float>(logicalH_) : 1.0f;
    mouse_.x = static_cast<float>(logicalX) * sx;
    mouse_.y = static_cast<float>(logicalY) * sy;
}

bool OsWindow::handleEvent(const SDL_Event& ev) noexcept {
    if (!isOpen()) return false;
    const Uint32 id = windowId();

    switch (ev.type) {
        case SDL_WINDOWEVENT:
            if (ev.window.windowID != id) return false;
            if (ev.window.event == SDL_WINDOWEVENT_CLOSE) closeRequested_ = true;
            if (ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED || ev.window.event == SDL_WINDOWEVENT_RESIZED) {
                refreshDrawableSize();
            }
            if (ev.window.event == SDL_WINDOWEVENT_LEAVE && !mouse_.leftDown) {
                mouse_.x = mouse_.y = -1.0f;   // nothing is under the pointer any more
            }
            return true;
        case SDL_MOUSEMOTION:
            if (ev.motion.windowID != id) return false;
            hadInput_ = true;
            setMouse(ev.motion.x, ev.motion.y);
            return true;
        case SDL_MOUSEWHEEL:
            if (ev.wheel.windowID != id) return false;
            hadInput_ = true;
            if ((SDL_GetModState() & KMOD_SHIFT) != 0) {
                mouse_.wheelX -= static_cast<float>(ev.wheel.y);   // Shift + wheel scrolls sideways, as in the main window
            } else {
                mouse_.wheelX += static_cast<float>(ev.wheel.x);
                mouse_.wheelY += static_cast<float>(ev.wheel.y);
            }
            return true;
        case SDL_MOUSEBUTTONDOWN:
            if (ev.button.windowID != id) return false;
            hadInput_ = true;
            setMouse(ev.button.x, ev.button.y);
            if (ev.button.button == SDL_BUTTON_RIGHT) mouse_.rightPressed = true;
            if (ev.button.button == SDL_BUTTON_LEFT) {
                if (!mouse_.leftDown) mouse_.leftPressed = true;
                if (ev.button.clicks == 2) mouse_.leftDoubleClicked = true;
                mouse_.leftDown = true;
                SDL_CaptureMouse(SDL_TRUE);   // keep the drag going when the pointer leaves the window
            }
            return true;
        case SDL_MOUSEBUTTONUP:
            if (ev.button.windowID != id) return false;
            hadInput_ = true;
            setMouse(ev.button.x, ev.button.y);
            if (ev.button.button == SDL_BUTTON_LEFT) {
                if (mouse_.leftDown) mouse_.leftReleased = true;
                mouse_.leftDown = false;
                SDL_CaptureMouse(SDL_FALSE);
            }
            return true;
        default:
            return false;
    }
}

void OsWindow::endInput() noexcept {
    mouse_.leftPressed = false;
    mouse_.leftReleased = false;
    mouse_.rightPressed = false;
    mouse_.leftDoubleClicked = false;
    mouse_.wheelX = 0.0f;
    mouse_.wheelY = 0.0f;
    hadInput_ = false;
}

void OsWindow::beginFrame(ColorRgb clear) noexcept {
    if (!isOpen()) return;
    SDL_GL_MakeCurrent(window_, glContext_);
    refreshDrawableSize();
    glViewport(0, 0, drawableW_, drawableH_);
    glClearColor(clear.r, clear.g, clear.b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
}

void OsWindow::beginFrameViewport(ColorRgb clear, int vx, int vy, int vw, int vh) noexcept {
    if (!isOpen()) return;
    SDL_GL_MakeCurrent(window_, glContext_);
    refreshDrawableSize();
    glViewport(vx, vy, vw, vh);
    glClearColor(clear.r, clear.g, clear.b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
}

void OsWindow::pollModifiers() noexcept {
    const Uint32 mods = SDL_GetModState();
    mouse_.ctrlHeld = (mods & KMOD_CTRL) != 0;
    mouse_.shiftHeld = (mods & KMOD_SHIFT) != 0;
}

void OsWindow::endFrame() noexcept {
    if (!isOpen()) return;
    SDL_GL_SwapWindow(window_);
    SDL_GL_MakeCurrent(parentWindow_, parentContext_);
}

} // namespace aura::ui

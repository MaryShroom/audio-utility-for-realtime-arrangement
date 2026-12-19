#include "ui/OsWindow.hpp"

#include <SDL2/SDL_opengl.h>

#include <algorithm>

namespace aura::ui {

bool OsWindow::open(const char* title, int x, int y, int width, int height) noexcept {
    close();

    // Whatever is current now is the main window: it is made current again after every frame.
    parentWindow_ = SDL_GL_GetCurrentWindow();
    parentContext_ = SDL_GL_GetCurrentContext();
    if (parentWindow_ == nullptr || parentContext_ == nullptr) return false;

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    window_ = SDL_CreateWindow(title, x, y, width, height,
                               SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (window_ == nullptr) {
        close();
        return false;
    }
    SDL_SetWindowMinimumSize(window_, 320, 160);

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
        SDL_GL_MakeCurrent(window_, glContext_);   // its GL objects are freed in its own context
        batch_.shutdown();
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
            setMouse(ev.motion.x, ev.motion.y);
            return true;
        case SDL_MOUSEWHEEL:
            if (ev.wheel.windowID != id) return false;
            if ((SDL_GetModState() & KMOD_SHIFT) != 0) {
                mouse_.wheelX -= static_cast<float>(ev.wheel.y);   // Shift + wheel scrolls sideways, as in the main window
            } else {
                mouse_.wheelX += static_cast<float>(ev.wheel.x);
                mouse_.wheelY += static_cast<float>(ev.wheel.y);
            }
            return true;
        case SDL_MOUSEBUTTONDOWN:
            if (ev.button.windowID != id) return false;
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
}

void OsWindow::beginFrame(ColorRgb clear) noexcept {
    if (!isOpen()) return;
    SDL_GL_MakeCurrent(window_, glContext_);
    refreshDrawableSize();
    glViewport(0, 0, drawableW_, drawableH_);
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

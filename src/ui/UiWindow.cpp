#include "ui/UiWindow.hpp"
#include "ui/OsWindow.hpp"
#include "ui/PianoKeys.hpp"
#include "ui/AuraTheme.hpp"

#include <SDL2/SDL.h>
#include <SDL2/SDL_opengl.h>

#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <iostream>

namespace aura::ui {

namespace {
constexpr int kPedalScancode = 43;   // Tab (SDL_SCANCODE_TAB): the computer keyboard's sustain pedal
}

// Starts SDL's video system, on X11 when there is one (XWayland on a Wayland desktop). On native
// Wayland SDL cannot keep a window on top, restore a window position or read the global pointer
// position, and the OS windows need all three. A SDL_VIDEODRIVER in the environment always wins
// (SDL_VIDEODRIVER=wayland to try native Wayland). No X11 (or it fails): whatever SDL picks.
bool initVideo() noexcept {
    const char* chosen = std::getenv("SDL_VIDEODRIVER");
    const bool userChose = chosen != nullptr && chosen[0] != '\0';
    if (!userChose && std::getenv("DISPLAY") != nullptr) {
        SDL_SetHint(SDL_HINT_VIDEODRIVER, "x11");
        if (SDL_InitSubSystem(SDL_INIT_VIDEO) == 0) return true;
        std::cerr << "AURA: X11 video driver not available, using SDL's default\n";
        SDL_SetHint(SDL_HINT_VIDEODRIVER, "");   // empty = let SDL choose
    }
    return SDL_InitSubSystem(SDL_INIT_VIDEO) == 0;
}

UiWindow::UiWindow(const UiConfig& cfg)
    : width_(cfg.width),
      height_(cfg.height),
      targetFps_(cfg.targetFps > 0 ? cfg.targetFps : 30u) {
    if (SDL_WasInit(SDL_INIT_VIDEO) == 0) {
        if (!initVideo()) {
            shutdown();
            return;
        }
    }

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    // A saved place is used when it is still on a display (else the window opens centred, as without one).
    int winX = SDL_WINDOWPOS_CENTERED;
    int winY = SDL_WINDOWPOS_CENTERED;
    Uint32 flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    if (cfg.hasPlace) {
        int x = cfg.x, y = cfg.y, w = std::max(640, cfg.width), h = std::max(400, cfg.height);
        if (OsWindow::restoreRect(x, y, w, h)) {
            winX = x;
            winY = y;
            width_ = w;
            height_ = h;
        }
        if (cfg.maximized) flags |= SDL_WINDOW_MAXIMIZED;
    }
    window_ = SDL_CreateWindow(cfg.title.c_str(), winX, winY, width_, height_, flags);
    if (cfg.hasPlace && cfg.maximized) {   // the saved normal rect stays until the window reports that it is maximized
        normX_ = winX == SDL_WINDOWPOS_CENTERED ? 0 : winX;
        normY_ = winY == SDL_WINDOWPOS_CENTERED ? 0 : winY;
        normW_ = width_;
        normH_ = height_;
        maximized_ = true;
        waitMaximized_ = 120;
    }
    if (!window_) {
        shutdown();
        return;
    }

    constexpr int kMinWindowWidth = 640;
    constexpr int kMinWindowHeight = 400;
    SDL_SetWindowMinimumSize(window_, kMinWindowWidth, kMinWindowHeight);

    glContext_ = SDL_GL_CreateContext(window_);
    if (!glContext_) {
        shutdown();
        return;
    }

    SDL_GL_MakeCurrent(window_, glContext_);
    SDL_GL_SetSwapInterval(cfg.vsync ? 1 : 0);

    refreshDrawableSize();
}

UiWindow::~UiWindow() noexcept {
    shutdown();
}

void UiWindow::shutdown() noexcept {
    if (glContext_) {
        SDL_GL_DeleteContext(glContext_);
        glContext_ = nullptr;
    }
    if (window_) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
}

void UiWindow::setPianoKeys(bool on) noexcept {
    pianoKeysOn_ = on;
}

void UiWindow::setTextInput(bool on) noexcept {
    textInputOn_ = on;
    if (on) SDL_StartTextInput();
    else SDL_StopTextInput();
}

std::string UiWindow::clipboardText() const {
    std::string out;
    if (char* p = SDL_GetClipboardText(); p != nullptr) {
        out = p;
        SDL_free(p);
    }
    return out;
}

void UiWindow::setTitle(const std::string& title) const noexcept {
    if (window_ != nullptr) SDL_SetWindowTitle(window_, title.c_str());
}

void UiWindow::setClipboardText(const std::string& text) const noexcept {
    SDL_SetClipboardText(text.c_str());
}

bool UiWindow::pollEvents(int timeoutMs) noexcept {
    if (!window_) {
        shouldClose_ = true;
        return false;
    }

    // One-frame events are cleared here: a new one in MouseInputState must be added to this list.
    mouse_.leftPressed = false;
    mouse_.leftReleased = false;
    mouse_.wheelX = 0.0f;
    mouse_.wheelY = 0.0f;
    mouse_.rightPressed = false;
    mouse_.deletePressed = false;
    mouse_.copyPressed = false;
    mouse_.cutPressed = false;
    mouse_.pastePressed = false;
    mouse_.selectAllPressed = false;
    mouse_.leftDoubleClicked = false;
    mouse_.deselectPressed = false;
    mouse_.menuUp = mouse_.menuDown = mouse_.menuLeft = mouse_.menuRight = mouse_.menuEnter = false;
    mouse_.toggleLeftPressed = false;
    mouse_.toggleBottomPressed = false;
    mouse_.toggleRightPressed = false;
    mouse_.undoPressed = false;
    mouse_.savePressed = false;
    mouse_.saveAsPressed = false;
    mouse_.openPressed = false;
    mouse_.windowLeftPressed = mouse_.windowBottomPressed = mouse_.windowRightPressed = false;
    mouse_.redoPressed = false;
    mouse_.splitPressed = false;
    mouse_.duplicatePressed = false;
    mouse_.duplicateSharedPressed = false;
    mouse_.makeUniquePressed = false;
    mouse_.zoomInPressed = false;
    mouse_.zoomOutPressed = false;
    mouse_.zoomResetPressed = false;
    mouse_.pianoKeyCount = 0;
    mouse_.pianoOctave = 0;
    mouse_.pianoPedal = 0;
    mouse_.text[0] = '\0';
    mouse_.backspaceKey = false;
    mouse_.deleteKey = false;
    mouse_.leftKey = false;
    mouse_.rightKey = false;
    mouse_.homeKey = false;
    mouse_.endKey = false;
    mouse_.enterKey = false;
    bool shiftOnKey = false;   // Shift as the key press itself reported it

    SDL_Event ev{};
    if (SDL_WaitEventTimeout(&ev, std::max(0, timeoutMs)) != 0) {
        do {
            // Another OS window's mouse / wheel / window events are not ours.
            if (extraEvent_ != nullptr) {
                Uint32 target = 0;
                switch (ev.type) {
                    case SDL_WINDOWEVENT:      target = ev.window.windowID; break;
                    case SDL_MOUSEMOTION:      target = ev.motion.windowID; break;
                    case SDL_MOUSEBUTTONDOWN:
                    case SDL_MOUSEBUTTONUP:    target = ev.button.windowID; break;
                    case SDL_MOUSEWHEEL:       target = ev.wheel.windowID; break;
                    default: break;
                }
                if (target != 0 && target != SDL_GetWindowID(window_)) {
                    extraEvent_(ev, extraEventUser_);
                    continue;   // (in a do-while this jumps to the loop condition)
                }
            }
            switch (ev.type) {
                case SDL_QUIT:
                    shouldClose_ = true;
                    break;
                case SDL_WINDOWEVENT:
                    if (ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
                        ev.window.event == SDL_WINDOWEVENT_RESIZED) {
                        refreshDrawableSize();
                    }
                    // With a second window open SDL no longer sends SDL_QUIT for this one.
                    if (ev.window.event == SDL_WINDOWEVENT_CLOSE) shouldClose_ = true;

                    // The pointer went to another window or the desktop: nothing here is hovered any more
                    // (a drag keeps its position: the button is still down).
                    if (ev.window.event == SDL_WINDOWEVENT_LEAVE && !mouse_.leftDown) {
                        mouse_.x = mouse_.y = -1.0f;
                    }
                    break;
                case SDL_MOUSEMOTION:
                    updateMousePos(ev.motion.x, ev.motion.y);
                    break;
                case SDL_MOUSEWHEEL:
                    if ((SDL_GetModState() & KMOD_SHIFT) != 0) {
                        // Shift + wheel scrolls sideways
                        mouse_.wheelX -= static_cast<float>(ev.wheel.y);
                    } else {
                        mouse_.wheelX += static_cast<float>(ev.wheel.x);
                        mouse_.wheelY += static_cast<float>(ev.wheel.y);
                    }
                    break;
                case SDL_TEXTINPUT:
                    if (textInputOn_) {
                        const std::size_t cap = sizeof(mouse_.text) - 1;
                        std::size_t used = 0;
                        while (used < cap && mouse_.text[used] != '\0') {
                            ++used;
                        }
                        const std::size_t avail = cap - used;
                        if (avail > 0) {
                            std::strncat(mouse_.text, ev.text.text, avail);
                        }
                    }
                    break;
                case SDL_KEYUP: {
                    if (static_cast<int>(ev.key.keysym.scancode) == kPedalScancode && pedalDown_) {
                        pedalDown_ = false;
                        mouse_.pianoPedal = -1;
                    }
                    const int idx = pianoKeyIndex(static_cast<int>(ev.key.keysym.scancode));
                    if (idx >= 0 && pianoDown_[static_cast<std::size_t>(idx)]) {
                        pianoDown_[static_cast<std::size_t>(idx)] = false;
                        if (mouse_.pianoKeyCount < 16) mouse_.pianoKeys[mouse_.pianoKeyCount++] = static_cast<std::int8_t>(-(idx + 1));
                    }
                    break;
                }
                case SDL_KEYDOWN:
                    // The computer keyboard as a piano: only keys of this window, never with Ctrl / Alt / the logo key,
                    // never while a text box is being typed in.
                    if (pianoKeysOn_ && !textInputOn_ && ev.key.repeat == 0 && ev.key.windowID == SDL_GetWindowID(window_) &&
                        (ev.key.keysym.mod & (KMOD_CTRL | KMOD_ALT | KMOD_GUI)) == 0) {
                        const int idx = pianoKeyIndex(static_cast<int>(ev.key.keysym.scancode));
                        if (idx >= 0 && !pianoDown_[static_cast<std::size_t>(idx)]) {
                            pianoDown_[static_cast<std::size_t>(idx)] = true;
                            if (mouse_.pianoKeyCount < 16) mouse_.pianoKeys[mouse_.pianoKeyCount++] = static_cast<std::int8_t>(idx + 1);
                        }
                        if (static_cast<int>(ev.key.keysym.scancode) == kPedalScancode && !pedalDown_) {
                            pedalDown_ = true;
                            mouse_.pianoPedal = 1;
                        }
                        if (ev.key.keysym.sym == SDLK_LEFT) --mouse_.pianoOctave;
                        if (ev.key.keysym.sym == SDLK_RIGHT) ++mouse_.pianoOctave;
                    }
                    switch (ev.key.keysym.sym) {
                        case SDLK_UP:    mouse_.menuUp = true; break;
                        case SDLK_DOWN:  mouse_.menuDown = true; break;
                        case SDLK_LEFT:  if (ev.key.repeat == 0) mouse_.menuLeft = true; break;
                        case SDLK_RIGHT: if (ev.key.repeat == 0) mouse_.menuRight = true; break;
                        case SDLK_RETURN:
                        case SDLK_KP_ENTER: if (ev.key.repeat == 0) mouse_.menuEnter = true; break;
                        default: break;
                    }
                    if (textInputOn_) {
                        if ((ev.key.keysym.mod & KMOD_SHIFT) != 0) shiftOnKey = true;
                        switch (ev.key.keysym.sym) {
                            case SDLK_BACKSPACE: mouse_.backspaceKey = true; break;
                            case SDLK_DELETE:    mouse_.deleteKey = true; break;
                            case SDLK_LEFT:      mouse_.leftKey = true; break;
                            case SDLK_RIGHT:     mouse_.rightKey = true; break;
                            case SDLK_HOME:      mouse_.homeKey = true; break;
                            case SDLK_END:       mouse_.endKey = true; break;
                            case SDLK_RETURN:
                            case SDLK_KP_ENTER:  if (ev.key.repeat == 0) mouse_.enterKey = true; break;
                            default: break;
                        }
                    }
                    if (ev.key.repeat == 0) {
                        // F1/F2/F3 fold the panels; with Shift the same key sends that panel to its own window.
                        const bool shift = (ev.key.keysym.mod & KMOD_SHIFT) != 0;
                        const SDL_Keycode k = ev.key.keysym.sym;
                        if (k == SDLK_F1) (shift ? mouse_.windowLeftPressed : mouse_.toggleLeftPressed) = true;
                        if (k == SDLK_F2) (shift ? mouse_.windowBottomPressed : mouse_.toggleBottomPressed) = true;
                        if (k == SDLK_F3) (shift ? mouse_.windowRightPressed : mouse_.toggleRightPressed) = true;
                    }
                    if (ev.key.repeat == 0 && ev.key.keysym.sym == SDLK_ESCAPE) {
                        mouse_.deselectPressed = true;
                    }
                    if (!textInputOn_) {
                        if (ev.key.repeat == 0 &&
                            (ev.key.keysym.sym == SDLK_DELETE || ev.key.keysym.sym == SDLK_BACKSPACE)) {
                            mouse_.deletePressed = true;
                        }
                        if (ev.key.repeat == 0 && ev.key.keysym.sym == SDLK_s && (ev.key.keysym.mod & KMOD_CTRL) == 0 && !pianoKeysOn_) {
                            mouse_.splitPressed = true;   // S
                        }
                        if (ev.key.repeat == 0 && ev.key.keysym.sym == SDLK_u && (ev.key.keysym.mod & KMOD_CTRL) == 0 && !pianoKeysOn_) {
                            mouse_.makeUniquePressed = true;   // U
                        }
                        if ((ev.key.keysym.mod & KMOD_CTRL) != 0) {   // these repeat while held
                            const auto k = ev.key.keysym.sym;
                            if (k == SDLK_EQUALS || k == SDLK_PLUS || k == SDLK_KP_PLUS) mouse_.zoomInPressed = true;
                            if (k == SDLK_MINUS || k == SDLK_KP_MINUS) mouse_.zoomOutPressed = true;
                            if (ev.key.repeat == 0 && (k == SDLK_0 || k == SDLK_KP_0)) mouse_.zoomResetPressed = true;
                        }
                        if (ev.key.repeat == 0 && (ev.key.keysym.mod & KMOD_CTRL) != 0) {
                            const bool shift = (ev.key.keysym.mod & KMOD_SHIFT) != 0;

                            if (ev.key.keysym.sym == SDLK_z) {
                                if (shift) mouse_.redoPressed = true;     // Ctrl+Shift+Z
                                else mouse_.undoPressed = true;           // Ctrl+Z
                            }
                            if (ev.key.keysym.sym == SDLK_y) mouse_.redoPressed = true;        // Ctrl+Y
                            if (ev.key.keysym.sym == SDLK_s) {
                                if (shift) mouse_.saveAsPressed = true;   // Ctrl+Shift+S
                                else mouse_.savePressed = true;           // Ctrl+S
                            }
                            if (ev.key.keysym.sym == SDLK_o) mouse_.openPressed = true;   // Ctrl+O
                            if (ev.key.keysym.sym == SDLK_d) {
                                if (shift) mouse_.duplicateSharedPressed = true;   // Ctrl+Shift+D
                                else mouse_.duplicatePressed = true;               // Ctrl+D
                            }
                            if (ev.key.keysym.sym == SDLK_c) mouse_.copyPressed = true;
                            if (ev.key.keysym.sym == SDLK_x) mouse_.cutPressed = true;
                            if (ev.key.keysym.sym == SDLK_v) mouse_.pastePressed = true;
                            if (ev.key.keysym.sym == SDLK_a) {
                                if (shift) mouse_.deselectPressed = true;   // Ctrl+Shift+A
                                else mouse_.selectAllPressed = true;        // Ctrl+A
                            }
                        }
                    }
                    // Copy / cut / paste / select all also work inside a text box (the rename box).
                    if (ev.key.repeat == 0 && (ev.key.keysym.mod & KMOD_CTRL) != 0) {
                        const bool shift = (ev.key.keysym.mod & KMOD_SHIFT) != 0;
                        if (ev.key.keysym.sym == SDLK_c) mouse_.copyPressed = true;
                        if (ev.key.keysym.sym == SDLK_x) mouse_.cutPressed = true;
                        if (ev.key.keysym.sym == SDLK_v) mouse_.pastePressed = true;
                        if (ev.key.keysym.sym == SDLK_a) {
                            if (shift) mouse_.deselectPressed = true;   // Ctrl+Shift+A
                            else mouse_.selectAllPressed = true;        // Ctrl+A
                        }
                    }
                    break;
                case SDL_MOUSEBUTTONDOWN:
                    if (ev.button.button == SDL_BUTTON_RIGHT) {
                        updateMousePos(ev.button.x, ev.button.y);
                        mouse_.rightPressed = true;
                    }
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        updateMousePos(ev.button.x, ev.button.y);
                        if (!mouse_.leftDown) mouse_.leftPressed = true;
                        if (ev.button.clicks == 2) mouse_.leftDoubleClicked = true;
                        mouse_.leftDown = true;
                    }
                    break;
                case SDL_MOUSEBUTTONUP:
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        updateMousePos(ev.button.x, ev.button.y);
                        if (mouse_.leftDown) mouse_.leftReleased = true;

                        mouse_.leftDown = false;
                        mouse_.scrubbingTimeline = false;
                    }
                    break;
                default:
                    break;
            }
        } while (SDL_PollEvent(&ev) != 0);
    }
    mouse_.ctrlHeld = (SDL_GetModState() & KMOD_CTRL) != 0;
    mouse_.shiftHeld = shiftOnKey || (SDL_GetModState() & KMOD_SHIFT) != 0;

    return !shouldClose_;
}

bool UiWindow::screenPoint(float px, float py, int& screenX, int& screenY) const noexcept {
    if (window_ == nullptr || drawableWidth_ < 1 || drawableHeight_ < 1) return false;
    const char* driver = SDL_GetCurrentVideoDriver();
    if (driver != nullptr && std::strcmp(driver, "wayland") == 0) return false;
    int wx = 0, wy = 0, ww = 0, wh = 0;
    SDL_GetWindowPosition(window_, &wx, &wy);
    SDL_GetWindowSize(window_, &ww, &wh);
    screenX = wx + static_cast<int>(px * static_cast<float>(ww) / static_cast<float>(drawableWidth_));
    screenY = wy + static_cast<int>(py * static_cast<float>(wh) / static_cast<float>(drawableHeight_));
    return true;
}

void UiWindow::refreshPlacement() noexcept {
    if (window_ == nullptr) return;
    const Uint32 f = SDL_GetWindowFlags(window_);
    maximized_ = (f & SDL_WINDOW_MAXIMIZED) != 0;
    if (maximized_) waitMaximized_ = 0;
    if (waitMaximized_ > 0) {   // still opening maximized: keep the saved rect and the saved state
        --waitMaximized_;
        maximized_ = true;
        return;
    }
    if (maximized_ || (f & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP)) != 0) return;   // (keeps the normal rect)
    SDL_GetWindowPosition(window_, &normX_, &normY_);
    SDL_GetWindowSize(window_, &normW_, &normH_);
}

int UiWindow::displayIndex() const noexcept {
    return window_ != nullptr ? SDL_GetWindowDisplayIndex(window_) : -1;
}

void UiWindow::beginFrame() noexcept {
    if (!window_ || !glContext_) return;
    SDL_GL_MakeCurrent(window_, glContext_);
    glViewport(0, 0, drawableWidth_, drawableHeight_);
    glClearColor(theme::kClear.r, theme::kClear.g, theme::kClear.b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
}

void UiWindow::endFrame() noexcept {
    if (!window_) return;
    SDL_GL_SwapWindow(window_);
}

void UiWindow::paceFrame(std::uint64_t frameStartTicksMs) const noexcept {
    const std::uint64_t frameBudgetMs = 1000u / targetFps_;
    const std::uint64_t nowMs = SDL_GetTicks64();
    const std::uint64_t elapsedMs = (nowMs >= frameStartTicksMs) ? (nowMs - frameStartTicksMs) : 0u;
    if (elapsedMs < frameBudgetMs) {
        SDL_Delay(static_cast<std::uint32_t>(frameBudgetMs - elapsedMs));
    }
}

void UiWindow::refreshDrawableSize() noexcept {
    if (!window_) return;
    int winW = width_;
    int winH = height_;
    SDL_GetWindowSize(window_, &winW, &winH);

    int pxW = winW;
    int pxH = winH;
    if (glContext_) {
        SDL_GL_GetDrawableSize(window_, &pxW, &pxH);
    }

    width_ = std::max(1, winW);
    height_ = std::max(1, winH);
    drawableWidth_ = std::max(1, pxW);
    drawableHeight_ = std::max(1, pxH);
}

void UiWindow::updateMousePos(int logicalX, int logicalY) noexcept {
    const float scaleX = static_cast<float>(drawableWidth_) / static_cast<float>(std::max(1, width_));
    const float scaleY = static_cast<float>(drawableHeight_) / static_cast<float>(std::max(1, height_));
    mouse_.x = static_cast<float>(logicalX) * scaleX;
    mouse_.y = static_cast<float>(logicalY) * scaleY;
}

} // namespace aura::ui

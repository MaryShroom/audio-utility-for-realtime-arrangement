#include "ui/UiWindow.hpp"

#include <SDL2/SDL.h>
#include <SDL2/SDL_opengl.h>

#include <algorithm>

namespace aura::ui {

UiWindow::UiWindow(const UiConfig& cfg)
    : width_(cfg.width),
      height_(cfg.height),
      targetFps_(cfg.targetFps > 0 ? cfg.targetFps : 30u) {
    if (SDL_WasInit(SDL_INIT_VIDEO) == 0) {
        if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) {
            shutdown();
            return;
        }
    }

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    window_ = SDL_CreateWindow(
        cfg.title.c_str(),
        SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED,
        width_,
        height_,
        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI
    );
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

bool UiWindow::pollEvents(int timeoutMs) noexcept {
    if (!window_) {
        shouldClose_ = true;
        return false;
    }

    mouse_.leftPressed = false;
    mouse_.leftReleased = false;

    SDL_Event ev{};
    if (SDL_WaitEventTimeout(&ev, std::max(0, timeoutMs)) != 0) {
        do {
            switch (ev.type) {
                case SDL_QUIT:
                    shouldClose_ = true;
                    break;
                case SDL_WINDOWEVENT:
                    if (ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                        width_ = ev.window.data1;
                        height_ = ev.window.data2;
                    }
                    break;
                case SDL_MOUSEMOTION:
                    mouse_.x = static_cast<float>(ev.motion.x);
                    mouse_.y = static_cast<float>(ev.motion.y);
                    break;
                case SDL_MOUSEBUTTONDOWN:
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        mouse_.x = static_cast<float>(ev.button.x);
                        mouse_.y = static_cast<float>(ev.button.y);
                        if (!mouse_.leftDown) {
                            mouse_.leftPressed = true;
                        }
                        mouse_.leftDown = true;
                    }
                    break;
                case SDL_MOUSEBUTTONUP:
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        mouse_.x = static_cast<float>(ev.button.x);
                        mouse_.y = static_cast<float>(ev.button.y);
                        if (mouse_.leftDown) {
                            mouse_.leftReleased = true;
                        }
                        mouse_.leftDown = false;
                        mouse_.scrubbingTimeline = false;
                    }
                    break;
                default:
                    break;
            }
        } while (SDL_PollEvent(&ev) != 0);
    }

    return !shouldClose_;
}

void UiWindow::beginFrame() noexcept {
    if (!window_ || !glContext_) return;
    SDL_GL_MakeCurrent(window_, glContext_);
    glViewport(0, 0, width_, height_);
    glClearColor(0.10f, 0.11f, 0.13f, 1.0f);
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

} // namespace aura::ui

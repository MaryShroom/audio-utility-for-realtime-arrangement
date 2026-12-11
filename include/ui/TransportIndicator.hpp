#pragma once

#include "ui/UiSnapshot.hpp"

#include <SDL2/SDL_opengl.h>

namespace aura::ui {

class TransportIndicator {
public:
    TransportIndicator() = default;
    ~TransportIndicator() noexcept;

    TransportIndicator(const TransportIndicator&) = delete;
    TransportIndicator& operator=(const TransportIndicator&) = delete;

    // Draws a transport status bar near the top of the viewport using OpenGL 3.3 Core.
    void render(const UiSnapshot& snapshot, int width, int height) noexcept;

private:
    bool ensureGlResources() noexcept;
    void destroyGlResources() noexcept;

    GLuint vao_{0};
    GLuint vbo_{0};
    GLuint shaderProgram_{0};
    bool initialized_{false};
    bool initFailed_{false};
};

} // namespace aura::ui

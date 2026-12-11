#pragma once

#include <SDL2/SDL_opengl.h>

#include <array>
#include <cstddef>

namespace aura::ui {

class QuadBatch {
public:
    // 256 quads * 6 vertices = 1536 vertices (~46 KB with 5 floats/vertex)
    static constexpr std::size_t kMaxQuads = 256;
    static constexpr std::size_t kVerticesPerQuad = 6;
    static constexpr std::size_t kMaxVertices = kMaxQuads * kVerticesPerQuad;

    struct Vertex {
        float x;
        float y;
        float r;
        float g;
        float b;
    };

    QuadBatch() = default;
    ~QuadBatch() noexcept;

    QuadBatch(const QuadBatch&) = delete;
    QuadBatch& operator=(const QuadBatch&) = delete;

    // Resets CPU vertex count for a new frame.
    void begin() noexcept;

    // Appends an axis-aligned quad in normalized device coordinates (-1..1).
    void addQuad(
        float left,
        float bottom,
        float right,
        float top,
        float r,
        float g,
        float b
    ) noexcept;

    // Uploads active vertices and issues a single draw call.
    void flush() noexcept;

    // Releases OpenGL objects while the GL context is still current.
    void shutdown() noexcept;

    [[nodiscard]] std::size_t quadCount() const noexcept { return quadCount_; }

private:
    bool ensureGlResources() noexcept;

    std::array<Vertex, kMaxVertices> vertices_{};
    std::size_t vertexCount_{0};
    std::size_t quadCount_{0};

    GLuint vao_{0};
    GLuint vbo_{0};
    GLuint shaderProgram_{0};
    bool initialized_{false};
    bool initFailed_{false};
};

} // namespace aura::ui

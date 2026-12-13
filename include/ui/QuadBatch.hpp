#pragma once

#include <SDL2/SDL_opengl.h>

#include <array>
#include <cstddef>

namespace aura::ui {

class QuadBatch {
public:
    // 256 quads * 6 vertices = 1536 vertices (~96 KB with 8 floats/vertex)
    static constexpr std::size_t kMaxQuads = 256;
    static constexpr std::size_t kVerticesPerQuad = 6;
    static constexpr std::size_t kMaxVertices = kMaxQuads * kVerticesPerQuad;

    struct Vertex {
        float x;
        float y;
        float r;
        float g;
        float b;
        float u;
        float v;
        float texMix; // 0.0f = solid quad, 1.0f = GL_RED glyph alpha mask
    };

    QuadBatch() = default;
    ~QuadBatch() noexcept;

    QuadBatch(const QuadBatch&) = delete;
    QuadBatch& operator=(const QuadBatch&) = delete;

    // Resets CPU vertex count for a new frame.
    void begin() noexcept;

    // Appends an axis-aligned solid quad in normalized device coordinates (-1..1).
    void addQuad(
        float left,
        float bottom,
        float right,
        float top,
        float r,
        float g,
        float b
    ) noexcept;

    // Appends a solid triangle in normalized device coordinates (-1..1).
    void addTriangle(
        float x0,
        float y0,
        float x1,
        float y1,
        float x2,
        float y2,
        float r,
        float g,
        float b
    ) noexcept;

    // Appends a filled circle/ellipse in normalized device coordinates (-1..1).
    // If segments == 0, an appropriate segment count is chosen automatically.
    void addCircle(
        float cx,
        float cy,
        float radiusX,
        float radiusY,
        float r,
        float g,
        float b,
        int segments = 0
    ) noexcept;

    // Appends an axis-aligned textured glyph quad in NDC (-1..1) with atlas UVs.
    void addTexturedQuad(
        float left,
        float bottom,
        float right,
        float top,
        float u0,
        float v0,
        float u1,
        float v1,
        float r,
        float g,
        float b,
        GLuint textureId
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
    GLuint activeTexture_{0};

    GLuint vao_{0};
    GLuint vbo_{0};
    GLuint shaderProgram_{0};
    bool initialized_{false};
    bool initFailed_{false};
    GLint glyphTexUniformLoc_{-1};
};

} // namespace aura::ui

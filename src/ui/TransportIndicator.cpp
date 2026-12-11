#include "ui/TransportIndicator.hpp"

#include <SDL2/SDL.h>

#include <algorithm>
#include <cmath>
#include <array>
#include <iostream>

namespace aura::ui {

namespace {

constexpr const char* kVertexShaderSrc = R"glsl(
#version 330 core
layout (location = 0) in vec2 aPos;
layout (location = 1) in vec3 aColor;

out vec3 vColor;

void main() {
    gl_Position = vec4(aPos, 0.0, 1.0);
    vColor = aColor;
}
)glsl";

constexpr const char* kFragmentShaderSrc = R"glsl(
#version 330 core
in vec3 vColor;
out vec4 FragColor;

void main() {
    FragColor = vec4(vColor, 1.0);
}
)glsl";

struct Vertex {
    float x;
    float y;
    float r;
    float g;
    float b;
};

// 3 quads * 2 triangles * 3 vertices = 18 vertices
constexpr std::size_t kQuadVertexCount = 6;
constexpr std::size_t kTotalVertices = kQuadVertexCount * 3;

float sanitizePeak(float v) noexcept {
    if (!std::isfinite(v) || v <= 0.0f) return 0.0f;
    return std::min(v, 1.5f);
}

void writeQuadTriangles(
    std::array<Vertex, kTotalVertices>& out,
    std::size_t& offset,
    float left,
    float bottom,
    float right,
    float top,
    float r,
    float g,
    float b
) noexcept {
    if (offset + kQuadVertexCount > out.size()) return;

    // Triangle 1: bottom-left, bottom-right, top-right
    out[offset + 0] = Vertex{left,  bottom, r, g, b};
    out[offset + 1] = Vertex{right, bottom, r, g, b};
    out[offset + 2] = Vertex{right, top,    r, g, b};

    // Triangle 2: bottom-left, top-right, top-left
    out[offset + 3] = Vertex{left,  bottom, r, g, b};
    out[offset + 4] = Vertex{right, top,    r, g, b};
    out[offset + 5] = Vertex{left,  top,    r, g, b};

    offset += kQuadVertexCount;
}

template <typename FnPtr>
bool loadGlFunc(FnPtr& outFn, const char* name) noexcept {
    void* ptr = SDL_GL_GetProcAddress(name);
    if (!ptr) return false;
    outFn = reinterpret_cast<FnPtr>(ptr);
    return true;
}

struct Gl33Procs {
    PFNGLGENVERTEXARRAYSPROC glGenVertexArrays{nullptr};
    PFNGLDELETEVERTEXARRAYSPROC glDeleteVertexArrays{nullptr};
    PFNGLBINDVERTEXARRAYPROC glBindVertexArray{nullptr};
    PFNGLGENBUFFERSPROC glGenBuffers{nullptr};
    PFNGLDELETEBUFFERSPROC glDeleteBuffers{nullptr};
    PFNGLBINDBUFFERPROC glBindBuffer{nullptr};
    PFNGLBUFFERDATAPROC glBufferData{nullptr};
    PFNGLENABLEVERTEXATTRIBARRAYPROC glEnableVertexAttribArray{nullptr};
    PFNGLVERTEXATTRIBPOINTERPROC glVertexAttribPointer{nullptr};
    PFNGLCREATESHADERPROC glCreateShader{nullptr};
    PFNGLSHADERSOURCEPROC glShaderSource{nullptr};
    PFNGLCOMPILESHADERPROC glCompileShader{nullptr};
    PFNGLGETSHADERIVPROC glGetShaderiv{nullptr};
    PFNGLGETSHADERINFOLOGPROC glGetShaderInfoLog{nullptr};
    PFNGLDELETESHADERPROC glDeleteShader{nullptr};
    PFNGLCREATEPROGRAMPROC glCreateProgram{nullptr};
    PFNGLATTACHSHADERPROC glAttachShader{nullptr};
    PFNGLLINKPROGRAMPROC glLinkProgram{nullptr};
    PFNGLGETPROGRAMIVPROC glGetProgramiv{nullptr};
    PFNGLGETPROGRAMINFOLOGPROC glGetProgramInfoLog{nullptr};
    PFNGLDELETEPROGRAMPROC glDeleteProgram{nullptr};
    PFNGLUSEPROGRAMPROC glUseProgram{nullptr};

    bool valid() const noexcept {
        return glGenVertexArrays && glDeleteVertexArrays && glBindVertexArray &&
               glGenBuffers && glDeleteBuffers && glBindBuffer && glBufferData &&
               glEnableVertexAttribArray && glVertexAttribPointer &&
               glCreateShader && glShaderSource && glCompileShader &&
               glGetShaderiv && glGetShaderInfoLog && glDeleteShader &&
               glCreateProgram && glAttachShader && glLinkProgram &&
               glGetProgramiv && glGetProgramInfoLog && glDeleteProgram &&
               glUseProgram;
    }
};

bool loadProcs(Gl33Procs& procs) noexcept {
    bool ok = true;
    ok = ok && loadGlFunc(procs.glGenVertexArrays, "glGenVertexArrays");
    ok = ok && loadGlFunc(procs.glDeleteVertexArrays, "glDeleteVertexArrays");
    ok = ok && loadGlFunc(procs.glBindVertexArray, "glBindVertexArray");
    ok = ok && loadGlFunc(procs.glGenBuffers, "glGenBuffers");
    ok = ok && loadGlFunc(procs.glDeleteBuffers, "glDeleteBuffers");
    ok = ok && loadGlFunc(procs.glBindBuffer, "glBindBuffer");
    ok = ok && loadGlFunc(procs.glBufferData, "glBufferData");
    ok = ok && loadGlFunc(procs.glEnableVertexAttribArray, "glEnableVertexAttribArray");
    ok = ok && loadGlFunc(procs.glVertexAttribPointer, "glVertexAttribPointer");
    ok = ok && loadGlFunc(procs.glCreateShader, "glCreateShader");
    ok = ok && loadGlFunc(procs.glShaderSource, "glShaderSource");
    ok = ok && loadGlFunc(procs.glCompileShader, "glCompileShader");
    ok = ok && loadGlFunc(procs.glGetShaderiv, "glGetShaderiv");
    ok = ok && loadGlFunc(procs.glGetShaderInfoLog, "glGetShaderInfoLog");
    ok = ok && loadGlFunc(procs.glDeleteShader, "glDeleteShader");
    ok = ok && loadGlFunc(procs.glCreateProgram, "glCreateProgram");
    ok = ok && loadGlFunc(procs.glAttachShader, "glAttachShader");
    ok = ok && loadGlFunc(procs.glLinkProgram, "glLinkProgram");
    ok = ok && loadGlFunc(procs.glGetProgramiv, "glGetProgramiv");
    ok = ok && loadGlFunc(procs.glGetProgramInfoLog, "glGetProgramInfoLog");
    ok = ok && loadGlFunc(procs.glDeleteProgram, "glDeleteProgram");
    ok = ok && loadGlFunc(procs.glUseProgram, "glUseProgram");
    return ok && procs.valid();
}

GLuint compileShader(const Gl33Procs& procs, GLenum type, const char* src) noexcept {
    const GLuint shader = procs.glCreateShader(type);
    if (shader == 0) return 0;

    procs.glShaderSource(shader, 1, &src, nullptr);
    procs.glCompileShader(shader);

    GLint status = GL_FALSE;
    procs.glGetShaderiv(shader, GL_COMPILE_STATUS, &status);
    if (status != GL_TRUE) {
        char log[512]{};
        procs.glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        std::cerr << "TransportIndicator shader compile error: " << log << '\n';
        procs.glDeleteShader(shader);
        return 0;
    }
    return shader;
}

} // namespace

TransportIndicator::~TransportIndicator() noexcept {
    destroyGlResources();
}

bool TransportIndicator::ensureGlResources() noexcept {
    if (initialized_) return true;
    if (initFailed_) return false;

    Gl33Procs procs{};
    if (!loadProcs(procs)) {
        initFailed_ = true;
        std::cerr << "TransportIndicator: failed to load OpenGL 3.3 entry points\n";
        return false;
    }

    const GLuint vs = compileShader(procs, GL_VERTEX_SHADER, kVertexShaderSrc);
    const GLuint fs = compileShader(procs, GL_FRAGMENT_SHADER, kFragmentShaderSrc);
    if (vs == 0 || fs == 0) {
        if (vs != 0) procs.glDeleteShader(vs);
        if (fs != 0) procs.glDeleteShader(fs);
        initFailed_ = true;
        return false;
    }

    const GLuint prog = procs.glCreateProgram();
    procs.glAttachShader(prog, vs);
    procs.glAttachShader(prog, fs);
    procs.glLinkProgram(prog);

    GLint linked = GL_FALSE;
    procs.glGetProgramiv(prog, GL_LINK_STATUS, &linked);
    procs.glDeleteShader(vs);
    procs.glDeleteShader(fs);

    if (linked != GL_TRUE) {
        char log[512]{};
        procs.glGetProgramInfoLog(prog, sizeof(log), nullptr, log);
        std::cerr << "TransportIndicator program link error: " << log << '\n';
        procs.glDeleteProgram(prog);
        initFailed_ = true;
        return false;
    }

    GLuint vao = 0;
    GLuint vbo = 0;
    procs.glGenVertexArrays(1, &vao);
    procs.glGenBuffers(1, &vbo);

    procs.glBindVertexArray(vao);
    procs.glBindBuffer(GL_ARRAY_BUFFER, vbo);
    procs.glBufferData(
        GL_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(sizeof(Vertex) * kTotalVertices),
        nullptr,
        GL_STREAM_DRAW
    );

    // location 0: vec2 aPos
    procs.glEnableVertexAttribArray(0);
    procs.glVertexAttribPointer(
        0,
        2,
        GL_FLOAT,
        GL_FALSE,
        static_cast<GLsizei>(sizeof(Vertex)),
        reinterpret_cast<const void*>(offsetof(Vertex, x))
    );

    // location 1: vec3 aColor
    procs.glEnableVertexAttribArray(1);
    procs.glVertexAttribPointer(
        1,
        3,
        GL_FLOAT,
        GL_FALSE,
        static_cast<GLsizei>(sizeof(Vertex)),
        reinterpret_cast<const void*>(offsetof(Vertex, r))
    );

    procs.glBindBuffer(GL_ARRAY_BUFFER, 0);
    procs.glBindVertexArray(0);

    vao_ = vao;
    vbo_ = vbo;
    shaderProgram_ = prog;
    initialized_ = true;
    return true;
}

void TransportIndicator::destroyGlResources() noexcept {
    if (!initialized_) return;

    Gl33Procs procs{};
    if (loadProcs(procs)) {
        if (vbo_ != 0) procs.glDeleteBuffers(1, &vbo_);
        if (vao_ != 0) procs.glDeleteVertexArrays(1, &vao_);
        if (shaderProgram_ != 0) procs.glDeleteProgram(shaderProgram_);
    }

    vbo_ = 0;
    vao_ = 0;
    shaderProgram_ = 0;
    initialized_ = false;
}

void TransportIndicator::render(const UiSnapshot& snapshot, int width, int height) noexcept {
    if (width <= 0 || height <= 0) return;

    if (!ensureGlResources()) return;

    Gl33Procs procs{};
    if (!loadProcs(procs)) return;

    const float barBottomY = 0.78f;
    const float barTopY = 0.92f;
    const float leftX = -0.92f;
    const float rightX = 0.92f;

    const float statusRightX = leftX + (rightX - leftX) * 0.25f;
    const float statusR = snapshot.playing ? 0.20f : 0.45f;
    const float statusG = snapshot.playing ? 0.75f : 0.48f;
    const float statusB = snapshot.playing ? 0.45f : 0.54f;

    // Max track peak meter bar in remaining strip
    const std::size_t count = std::min(snapshot.trackCount, kMaxSnapshotTracks);
    float maxPeak = 0.0f;
    for (std::size_t i = 0; i < count; ++i) {
        const float l = sanitizePeak(snapshot.tracks[i].peakLeft);
        const float r = sanitizePeak(snapshot.tracks[i].peakRight);
        maxPeak = std::max(maxPeak, std::max(l, r));
    }

    const float meterStartX = statusRightX + 0.04f;
    const float meterMaxWidth = std::max(0.0f, rightX - meterStartX);
    const float normalizedPeak = std::clamp(maxPeak, 0.0f, 1.0f);
    const float meterEndX = meterStartX + meterMaxWidth * normalizedPeak;

    std::array<Vertex, kTotalVertices> vertices{};
    std::size_t offset = 0;

    // 1. Background strip
    writeQuadTriangles(vertices, offset, leftX, barBottomY, rightX, barTopY, 0.18f, 0.20f, 0.24f);
    // 2. Play state segment
    writeQuadTriangles(vertices, offset, leftX, barBottomY, statusRightX, barTopY, statusR, statusG, statusB);
    // 3. Peak meter segment
    writeQuadTriangles(vertices, offset, meterStartX, barBottomY, meterEndX, barTopY, 0.25f, 0.60f, 0.95f);

    procs.glUseProgram(shaderProgram_);
    procs.glBindVertexArray(vao_);
    procs.glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    procs.glBufferData(
        GL_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(sizeof(Vertex) * vertices.size()),
        vertices.data(),
        GL_STREAM_DRAW
    );

    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertices.size()));

    procs.glBindBuffer(GL_ARRAY_BUFFER, 0);
    procs.glBindVertexArray(0);
    procs.glUseProgram(0);
}

} // namespace aura::ui

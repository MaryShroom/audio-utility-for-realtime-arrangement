#include "ui/QuadBatch.hpp"

#include <SDL2/SDL.h>

#include <cstddef>
#include <iostream>
#include <algorithm>
#include <cmath>

namespace aura::ui {

namespace {

constexpr const char* kVertexShaderSrc = R"glsl(
#version 330 core
layout (location = 0) in vec2 aPos;
layout (location = 1) in vec3 aColor;
layout (location = 2) in vec2 aUv;
layout (location = 3) in float aTexMix;
layout (location = 4) in float aCoverage;

out vec3 vColor;
out vec2 vUv;
out float vTexMix;
out float vCoverage;

void main() {
    gl_Position = vec4(aPos, 0.0, 1.0);
    vColor = aColor;
    vUv = aUv;
    vTexMix = aTexMix;
    vCoverage = aCoverage;
}
)glsl";

constexpr const char* kFragmentShaderSrc = R"glsl(
#version 330 core
in vec3 vColor;
in vec2 vUv;
in float vTexMix;
in float vCoverage;

uniform sampler2D uGlyphAtlas;

out vec4 FragColor;

void main() {
    float glyphAlpha = texture(uGlyphAtlas, vUv).r;
    float baseAlpha = mix(1.0, glyphAlpha, vTexMix);
    float alpha = clamp(baseAlpha * vCoverage, 0.0, 1.0);
    // Premultiplied alpha output
    FragColor = vec4(vColor * alpha, alpha);
}
)glsl";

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
    PFNGLBUFFERSUBDATAPROC glBufferSubData{nullptr};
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
    PFNGLGETUNIFORMLOCATIONPROC glGetUniformLocation{nullptr};
    PFNGLUNIFORM1IPROC glUniform1i{nullptr};
    PFNGLACTIVETEXTUREPROC glActiveTexture{nullptr};

    bool valid() const noexcept {
        return glGenVertexArrays && glDeleteVertexArrays && glBindVertexArray &&
               glGenBuffers && glDeleteBuffers && glBindBuffer &&
               glBufferData && glBufferSubData &&
               glEnableVertexAttribArray && glVertexAttribPointer &&
               glCreateShader && glShaderSource && glCompileShader &&
               glGetShaderiv && glGetShaderInfoLog && glDeleteShader &&
               glCreateProgram && glAttachShader && glLinkProgram &&
               glGetProgramiv && glGetProgramInfoLog && glDeleteProgram &&
               glUseProgram && glGetUniformLocation && glUniform1i &&
               glActiveTexture;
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
    ok = ok && loadGlFunc(procs.glBufferSubData, "glBufferSubData");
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
    ok = ok && loadGlFunc(procs.glGetUniformLocation, "glGetUniformLocation");
    ok = ok && loadGlFunc(procs.glUniform1i, "glUniform1i");
    ok = ok && loadGlFunc(procs.glActiveTexture, "glActiveTexture");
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
        std::cerr << "QuadBatch shader compile error: " << log << '\n';
        procs.glDeleteShader(shader);
        return 0;
    }
    return shader;
}

inline float sanitizeCoverage(float c) noexcept {
    if (!std::isfinite(c)) return 1.0f;
    return std::clamp(c, 0.0f, 1.0f);
}

inline void recordCoverage(float c, bool& hasFractional) noexcept {
    if (std::isfinite(c) && c < 0.999f) {
        hasFractional = true;
    }
}

} // namespace

QuadBatch::~QuadBatch() noexcept {
    shutdown();
}

void QuadBatch::begin() noexcept {
    vertexCount_ = 0;
    quadCount_ = 0;
    activeTexture_ = 0;
    hasFractionalCoverage_ = false;
}

void QuadBatch::addQuad(
    float left,
    float bottom,
    float right,
    float top,
    float r,
    float g,
    float b,
    float coverage
) noexcept {
    if (quadCount_ >= kMaxQuads || vertexCount_ + kVerticesPerQuad > kMaxVertices) {
        flush();
    }

    if (quadCount_ >= kMaxQuads || vertexCount_ + kVerticesPerQuad > kMaxVertices) {
        return;
    }

    if (activeTexture_ != 0 && vertexCount_ > 0) flush();

    const float cov = sanitizeCoverage(coverage);
    recordCoverage(cov, hasFractionalCoverage_);

    vertices_[vertexCount_ + 0] = Vertex{left,  bottom, r, g, b, 0.0f, 0.0f, 0.0f, cov};
    vertices_[vertexCount_ + 1] = Vertex{right, bottom, r, g, b, 0.0f, 0.0f, 0.0f, cov};
    vertices_[vertexCount_ + 2] = Vertex{right, top,    r, g, b, 0.0f, 0.0f, 0.0f, cov};

    vertices_[vertexCount_ + 3] = Vertex{left,  bottom, r, g, b, 0.0f, 0.0f, 0.0f, cov};
    vertices_[vertexCount_ + 4] = Vertex{right, top,    r, g, b, 0.0f, 0.0f, 0.0f, cov};
    vertices_[vertexCount_ + 5] = Vertex{left,  top,    r, g, b, 0.0f, 0.0f, 0.0f, cov};

    vertexCount_ += kVerticesPerQuad;
    ++quadCount_;
}

void QuadBatch::addTriangle(
    float x0,
    float y0,
    float x1,
    float y1,
    float x2,
    float y2,
    float r,
    float g,
    float b,
    float coverage
) noexcept {
    constexpr std::size_t kVerticesPerTriangle = 3;

    if (vertexCount_ + kVerticesPerTriangle > kMaxVertices) {
        flush();
    }

    if (vertexCount_ + kVerticesPerTriangle > kMaxVertices) {
        return;
    }

    if (activeTexture_ != 0 && vertexCount_ > 0) flush();

    const float cov = sanitizeCoverage(coverage);
    recordCoverage(cov, hasFractionalCoverage_);

    vertices_[vertexCount_ + 0] = Vertex{x0, y0, r, g, b, 0.0f, 0.0f, 0.0f, cov};
    vertices_[vertexCount_ + 1] = Vertex{x1, y1, r, g, b, 0.0f, 0.0f, 0.0f, cov};
    vertices_[vertexCount_ + 2] = Vertex{x2, y2, r, g, b, 0.0f, 0.0f, 0.0f, cov};

    vertexCount_ += kVerticesPerTriangle;
}

void QuadBatch::addTriangleCoverage(
    float x0,
    float y0,
    float c0,
    float x1,
    float y1,
    float c1,
    float x2,
    float y2,
    float c2,
    float r,
    float g,
    float b
) noexcept {
    constexpr std::size_t kVerticesPerTriangle = 3;

    if (!std::isfinite(x0) || !std::isfinite(y0) ||
        !std::isfinite(x1) || !std::isfinite(y1) ||
        !std::isfinite(x2) || !std::isfinite(y2)) {
        return;
    }

    if ((activeTexture_ != 0 && vertexCount_ > 0) ||
        (vertexCount_ + kVerticesPerTriangle > kMaxVertices)) {
        flush();
    }
    if (vertexCount_ + kVerticesPerTriangle > kMaxVertices) {
        return;
    }

    activeTexture_ = 0;

    const float sc0 = sanitizeCoverage(c0);
    const float sc1 = sanitizeCoverage(c1);
    const float sc2 = sanitizeCoverage(c2);

    recordCoverage(sc0, hasFractionalCoverage_);
    recordCoverage(sc1, hasFractionalCoverage_);
    recordCoverage(sc2, hasFractionalCoverage_);

    vertices_[vertexCount_ + 0] = Vertex{x0, y0, r, g, b, 0.0f, 0.0f, 0.0f, sc0};
    vertices_[vertexCount_ + 1] = Vertex{x1, y1, r, g, b, 0.0f, 0.0f, 0.0f, sc1};
    vertices_[vertexCount_ + 2] = Vertex{x2, y2, r, g, b, 0.0f, 0.0f, 0.0f, sc2};

    vertexCount_ += kVerticesPerTriangle;
}

void QuadBatch::addCircle(
    float cx,
    float cy,
    float radiusX,
    float radiusY,
    float r,
    float g,
    float b,
    int segments,
    float coverage
) noexcept {
    constexpr float kTwoPi = 6.28318530717958647692f;
    constexpr int kMinSegments = 8;
    constexpr int kMaxSegments = 64;
    constexpr std::size_t kVerticesPerTriangle = 3;

    if (!std::isfinite(cx) || !std::isfinite(cy) ||
        !std::isfinite(radiusX) || !std::isfinite(radiusY) ||
        radiusX <= 0.0f || radiusY <= 0.0f) {
        return;
    }

    int segs = segments;
    if (segs <= 0) {
        // Scale segments smoothly with approximate pixel-like radius in NDC units.
        const float avgRadiusNdc = 0.5f * (radiusX + radiusY);
        const float estimated = std::ceil(avgRadiusNdc * 96.0f);
        segs = static_cast<int>(std::clamp(estimated,
                                          static_cast<float>(kMinSegments),
                                          static_cast<float>(kMaxSegments)));
    } else {
        segs = std::clamp(segs, kMinSegments, kMaxSegments);
    }

    const std::size_t neededVertices = static_cast<std::size_t>(segs) * kVerticesPerTriangle;
    if (neededVertices > kMaxVertices) {
        return;
    }

    // Flush if switching away from a textured batch or if insufficient space remains.
    if ((activeTexture_ != 0 && vertexCount_ > 0) ||
        (vertexCount_ + neededVertices > kMaxVertices)) {
        flush();
    }

    if (vertexCount_ + neededVertices > kMaxVertices) {
        return;
    }

    activeTexture_ = 0;

    const float step = kTwoPi / static_cast<float>(segs);
    float prevAngle = 0.0f;
    float prevX = cx + radiusX * std::cos(prevAngle);
    float prevY = cy + radiusY * std::sin(prevAngle);

    const float cov = sanitizeCoverage(coverage);
    recordCoverage(cov, hasFractionalCoverage_);

    for (int i = 1; i <= segs; ++i) {
        const float angle = (i == segs) ? 0.0f : (static_cast<float>(i) * step);
        const float nextX = cx + radiusX * std::cos(angle);
        const float nextY = cy + radiusY * std::sin(angle);

        vertices_[vertexCount_ + 0] = Vertex{cx,    cy,    r, g, b, 0.0f, 0.0f, 0.0f, cov};
        vertices_[vertexCount_ + 1] = Vertex{prevX, prevY, r, g, b, 0.0f, 0.0f, 0.0f, cov};
        vertices_[vertexCount_ + 2] = Vertex{nextX, nextY, r, g, b, 0.0f, 0.0f, 0.0f, cov};

        vertexCount_ += kVerticesPerTriangle;
        prevX = nextX;
        prevY = nextY;
    }
}

void QuadBatch::addTexturedQuad(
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
    GLuint textureId,
    float coverage
) noexcept {
    if (textureId == 0) return;

    if (activeTexture_ != 0 && activeTexture_ != textureId && vertexCount_ > 0) {
        flush();
    }
    if (quadCount_ >= kMaxQuads || vertexCount_ + kVerticesPerQuad > kMaxVertices) {
        flush();
    }
    if (quadCount_ >= kMaxQuads || vertexCount_ + kVerticesPerQuad > kMaxVertices) {
        return;
    }

    activeTexture_ = textureId;

    // Top-down pixel layout has y=top at higher Y and y=bottom at lower Y;
    // v0 is top UV in atlas and v1 is bottom UV in atlas.
    const float cov = sanitizeCoverage(coverage);
    recordCoverage(cov, hasFractionalCoverage_);

    vertices_[vertexCount_ + 0] = Vertex{left,  bottom, r, g, b, u0, v1, 1.0f, cov};
    vertices_[vertexCount_ + 1] = Vertex{right, bottom, r, g, b, u1, v1, 1.0f, cov};
    vertices_[vertexCount_ + 2] = Vertex{right, top,    r, g, b, u1, v0, 1.0f, cov};

    vertices_[vertexCount_ + 3] = Vertex{left,  bottom, r, g, b, u0, v1, 1.0f, cov};
    vertices_[vertexCount_ + 4] = Vertex{right, top,    r, g, b, u1, v0, 1.0f, cov};
    vertices_[vertexCount_ + 5] = Vertex{left,  top,    r, g, b, u0, v0, 1.0f, cov};

    vertexCount_ += kVerticesPerQuad;
    ++quadCount_;
}

bool QuadBatch::ensureGlResources() noexcept {
    if (initialized_) return true;
    if (initFailed_) return false;

    Gl33Procs procs{};
    if (!loadProcs(procs)) {
        initFailed_ = true;
        std::cerr << "QuadBatch: failed to load OpenGL 3.3 entry points\n";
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
        std::cerr << "QuadBatch program link error: " << log << '\n';
        procs.glDeleteProgram(prog);
        initFailed_ = true;
        return false;
    }

    const GLint texLoc = procs.glGetUniformLocation(prog, "uGlyphAtlas");

    GLuint vao = 0;
    GLuint vbo = 0;
    procs.glGenVertexArrays(1, &vao);
    procs.glGenBuffers(1, &vbo);

    procs.glBindVertexArray(vao);
    procs.glBindBuffer(GL_ARRAY_BUFFER, vbo);
    procs.glBufferData(
        GL_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(sizeof(Vertex) * kMaxVertices),
        nullptr,
        GL_DYNAMIC_DRAW
    );

    procs.glEnableVertexAttribArray(0);
    procs.glVertexAttribPointer(
        0,
        2,
        GL_FLOAT,
        GL_FALSE,
        static_cast<GLsizei>(sizeof(Vertex)),
        reinterpret_cast<const void*>(offsetof(Vertex, x))
    );

    procs.glEnableVertexAttribArray(1);
    procs.glVertexAttribPointer(
        1,
        3,
        GL_FLOAT,
        GL_FALSE,
        static_cast<GLsizei>(sizeof(Vertex)),
        reinterpret_cast<const void*>(offsetof(Vertex, r))
    );

    procs.glEnableVertexAttribArray(2);
    procs.glVertexAttribPointer(
        2,
        2,
        GL_FLOAT,
        GL_FALSE,
        static_cast<GLsizei>(sizeof(Vertex)),
        reinterpret_cast<const void*>(offsetof(Vertex, u))
    );

    procs.glEnableVertexAttribArray(3);
    procs.glVertexAttribPointer(
        3,
        1,
        GL_FLOAT,
        GL_FALSE,
        static_cast<GLsizei>(sizeof(Vertex)),
        reinterpret_cast<const void*>(offsetof(Vertex, texMix))
    );

    procs.glEnableVertexAttribArray(4);
    procs.glVertexAttribPointer(
        4,
        1,
        GL_FLOAT,
        GL_FALSE,
        static_cast<GLsizei>(sizeof(Vertex)),
        reinterpret_cast<const void*>(offsetof(Vertex, coverage))
    );

    procs.glBindBuffer(GL_ARRAY_BUFFER, 0);
    procs.glBindVertexArray(0);

    vao_ = vao;
    vbo_ = vbo;
    shaderProgram_ = prog;
    glyphTexUniformLoc_ = texLoc;
    initialized_ = true;
    return true;
}

void QuadBatch::flush() noexcept {
    if (vertexCount_ == 0) return;
    if (!ensureGlResources()) {
        begin();
        return;
    }

    Gl33Procs procs{};
    if (!loadProcs(procs)) {
        begin();
        return;
    }

    const GLsizeiptr uploadBytes = static_cast<GLsizeiptr>(sizeof(Vertex) * vertexCount_);
    const GLboolean wasBlendEnabled = glIsEnabled(GL_BLEND);

    bool needsBlend = (activeTexture_ != 0) || hasFractionalCoverage_;
    if (needsBlend) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    }

    if (activeTexture_ != 0) {
        procs.glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, activeTexture_);
    }

    procs.glUseProgram(shaderProgram_);
    if (glyphTexUniformLoc_ >= 0) {
        procs.glUniform1i(glyphTexUniformLoc_, 0);
    }

    procs.glBindVertexArray(vao_);
    procs.glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    procs.glBufferSubData(GL_ARRAY_BUFFER, 0, uploadBytes, vertices_.data());

    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertexCount_));

    procs.glBindBuffer(GL_ARRAY_BUFFER, 0);
    procs.glBindVertexArray(0);
    procs.glUseProgram(0);

    if (needsBlend && wasBlendEnabled == GL_FALSE) glDisable(GL_BLEND);

    if (activeTexture_ != 0) glBindTexture(GL_TEXTURE_2D, 0);

    begin();
}

void QuadBatch::forget() noexcept {
    vbo_ = 0;
    vao_ = 0;
    shaderProgram_ = 0;
    glyphTexUniformLoc_ = -1;
    activeTexture_ = 0;
    hasFractionalCoverage_ = false;
    vertexCount_ = 0;
    quadCount_ = 0;
    initialized_ = false;
}

void QuadBatch::shutdown() noexcept {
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
    glyphTexUniformLoc_ = -1;
    activeTexture_ = 0;
    hasFractionalCoverage_ = false;
    vertexCount_ = 0;
    quadCount_ = 0;
    initialized_ = false;
}

} // namespace aura::ui

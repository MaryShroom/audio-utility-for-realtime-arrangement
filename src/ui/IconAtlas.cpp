#include "ui/IconAtlas.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace aura::ui {

namespace {

struct Vec2 {
    float x{0.0f};
    float y{0.0f};
};

struct Edge {
    float x0{0.0f}, y0{0.0f};
    float x1{0.0f}, y1{0.0f};
    int winding{1}; // +1 if y0 < y1, -1 if y0 > y1
};

void flattenQuad(Vec2 p0, Vec2 p1, Vec2 p2, float tolSq, std::vector<Vec2>& out, int depth = 0) {
    const float mx = 0.5f * (p0.x + p2.x);
    const float my = 0.5f * (p0.y + p2.y);
    const float dx = p1.x - mx;
    const float dy = p1.y - my;
    if (depth >= 8 || (dx * dx + dy * dy) <= tolSq) {
        out.push_back(p2);
        return;
    }
    const Vec2 p01{0.5f * (p0.x + p1.x), 0.5f * (p0.y + p1.y)};
    const Vec2 p12{0.5f * (p1.x + p2.x), 0.5f * (p1.y + p2.y)};
    const Vec2 p012{0.5f * (p01.x + p12.x), 0.5f * (p01.y + p12.y)};
    flattenQuad(p0, p01, p012, tolSq, out, depth + 1);
    flattenQuad(p012, p12, p2, tolSq, out, depth + 1);
}

void flattenCubic(Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3, float tolSq, std::vector<Vec2>& out, int depth = 0) {
    const float dx1 = p1.x - (p0.x + (p3.x - p0.x) / 3.0f);
    const float dy1 = p1.y - (p0.y + (p3.y - p0.y) / 3.0f);
    const float dx2 = p2.x - (p0.x + 2.0f * (p3.x - p0.x) / 3.0f);
    const float dy2 = p2.y - (p0.y + 2.0f * (p3.y - p0.y) / 3.0f);
    const float errSq = std::max(dx1 * dx1 + dy1 * dy1, dx2 * dx2 + dy2 * dy2);
    if (depth >= 8 || errSq <= tolSq) {
        out.push_back(p3);
        return;
    }
    const Vec2 p01{0.5f * (p0.x + p1.x), 0.5f * (p0.y + p1.y)};
    const Vec2 p12{0.5f * (p1.x + p2.x), 0.5f * (p1.y + p2.y)};
    const Vec2 p23{0.5f * (p2.x + p3.x), 0.5f * (p2.y + p3.y)};
    const Vec2 p012{0.5f * (p01.x + p12.x), 0.5f * (p01.y + p12.y)};
    const Vec2 p123{0.5f * (p12.x + p23.x), 0.5f * (p12.y + p23.y)};
    const Vec2 p0123{0.5f * (p012.x + p123.x), 0.5f * (p012.y + p123.y)};
    flattenCubic(p0, p01, p012, p0123, tolSq, out, depth + 1);
    flattenCubic(p0123, p123, p23, p3, tolSq, out, depth + 1);
}

std::vector<Edge> buildEdges(IconVectorDef def, float sizePx) {
    std::vector<Edge> edges;
    std::vector<Vec2> contour;
    Vec2 startPt{};
    Vec2 curPt{};
    bool hasSubpath = false;
    constexpr float kTolSq = 0.04f; // ~0.2px error

    auto flushContour = [&]() {
        if (!hasSubpath || contour.size() < 2) {
            contour.clear();
            hasSubpath = false;
            return;
        }
        if (contour.front().x != contour.back().x || contour.front().y != contour.back().y) {
            contour.push_back(contour.front());
        }
        for (std::size_t i = 0; i + 1 < contour.size(); ++i) {
            const Vec2 a = contour[i];
            const Vec2 b = contour[i + 1];
            if (a.y == b.y) continue;
            if (a.y < b.y) {
                edges.push_back(Edge{a.x, a.y, b.x, b.y, 1});
            } else {
                edges.push_back(Edge{b.x, b.y, a.x, a.y, -1});
            }
        }
        contour.clear();
        hasSubpath = false;
    };

    for (const PathCmd& cmd : def.commands) {
        switch (cmd.op) {
            case PathOp::MoveTo:
                flushContour();
                startPt = Vec2{cmd.x1 * sizePx, cmd.y1 * sizePx};
                curPt = startPt;
                contour.push_back(curPt);
                hasSubpath = true;
                break;
            case PathOp::LineTo: {
                if (!hasSubpath) break;
                const Vec2 next{cmd.x1 * sizePx, cmd.y1 * sizePx};
                contour.push_back(next);
                curPt = next;
                break;
            }
            case PathOp::QuadTo: {
                if (!hasSubpath) break;
                const Vec2 c1{cmd.x1 * sizePx, cmd.y1 * sizePx};
                const Vec2 end{cmd.x2 * sizePx, cmd.y2 * sizePx};
                flattenQuad(curPt, c1, end, kTolSq, contour);
                curPt = end;
                break;
            }
            case PathOp::CubicTo: {
                if (!hasSubpath) break;
                const Vec2 c1{cmd.x1 * sizePx, cmd.y1 * sizePx};
                const Vec2 c2{cmd.x2 * sizePx, cmd.y2 * sizePx};
                const Vec2 end{cmd.x3 * sizePx, cmd.y3 * sizePx};
                flattenCubic(curPt, c1, c2, end, kTolSq, contour);
                curPt = end;
                break;
            }
            case PathOp::Close:
                flushContour();
                curPt = startPt;
                break;
        }
    }
    flushContour();
    return edges;
}

void rasterizeIconToBuffer(
    IconVectorDef def,
    int iconSize,
    std::uint8_t* dstAtlas,
    int atlasStride,
    int dstX,
    int dstY
) {
    const std::vector<Edge> edges = buildEdges(def, static_cast<float>(iconSize));
    if (edges.empty()) return;

    constexpr int kSamples = 8;
    constexpr float kInvSamples = 1.0f / static_cast<float>(kSamples);

    struct Crossing {
        float x;
        int winding;
    };
    std::vector<Crossing> crossings;
    crossings.reserve(edges.size());

    for (int py = 0; py < iconSize; ++py) {
        std::vector<int> rowHits(static_cast<std::size_t>(iconSize), 0);

        for (int sy = 0; sy < kSamples; ++sy) {
            const float sampleY = static_cast<float>(py) + (static_cast<float>(sy) + 0.5f) * kInvSamples;
            crossings.clear();

            for (const Edge& e : edges) {
                if (sampleY >= e.y0 && sampleY < e.y1) {
                    const float t = (sampleY - e.y0) / (e.y1 - e.y0);
                    crossings.push_back(Crossing{e.x0 + t * (e.x1 - e.x0), e.winding});
                }
            }
            if (crossings.empty()) continue;

            std::sort(crossings.begin(), crossings.end(),
                [](const Crossing& a, const Crossing& b) noexcept { return a.x < b.x; });

            int windingSum = 0;
            std::size_t idx = 0;
            for (int px = 0; px < iconSize; ++px) {
                const int baseSubX = px * kSamples;
                for (int sx = 0; sx < kSamples; ++sx) {
                    const float sampleX = static_cast<float>(px) + (static_cast<float>(sx) + 0.5f) * kInvSamples;
                    while (idx < crossings.size() && crossings[idx].x <= sampleX) {
                        windingSum += crossings[idx].winding;
                        ++idx;
                    }
                    const bool inside = (def.fillRule == FillRule::EvenOdd)
                        ? ((windingSum & 1) != 0)
                        : (windingSum != 0);
                    if (inside) {
                        ++rowHits[static_cast<std::size_t>(px)];
                    }
                }
                (void)baseSubX;
            }
        }

        std::uint8_t* dstRow = dstAtlas + (dstY + py) * atlasStride + dstX;
        for (int px = 0; px < iconSize; ++px) {
            const int hits = rowHits[static_cast<std::size_t>(px)];
            const int alpha = (hits * 255 + (kSamples * kSamples) / 2) / (kSamples * kSamples);
            dstRow[px] = static_cast<std::uint8_t>(std::clamp(alpha, 0, 255));
        }
    }
}

} // namespace

IconAtlas::~IconAtlas() noexcept {
    shutdown();
}

bool IconAtlas::build(int iconPixelSize) noexcept {
    const int size = std::clamp(iconPixelSize, 8, 256);
    if (textureId_ != 0 && iconPixelSize_ == size) return true;

    shutdown();

    constexpr int kPad = 1;
    const int cellSize = size + kPad * 2;
    const int cols = 8;
    const int rows = static_cast<int>((kIconCount + static_cast<std::size_t>(cols) - 1) / static_cast<std::size_t>(cols));
    const int atlasW = cols * cellSize;
    const int atlasH = rows * cellSize;

    const std::size_t atlasPixels = static_cast<std::size_t>(atlasW) * static_cast<std::size_t>(atlasH);
    std::vector<std::uint8_t> pixels(atlasPixels, 0);

    for (std::size_t i = 0; i < kIconCount; ++i) {
        const auto id = static_cast<IconId>(i);
        const int col = static_cast<int>(i) % cols;
        const int row = static_cast<int>(i) / cols;
        const int dstX = col * cellSize + kPad;
        const int dstY = row * cellSize + kPad;

        rasterizeIconToBuffer(getIconDef(id), size, pixels.data(), atlasW, dstX, dstY);

        uvs_[i] = IconUv{
            .u0 = static_cast<float>(dstX) / static_cast<float>(atlasW),
            .v0 = static_cast<float>(dstY) / static_cast<float>(atlasH),
            .u1 = static_cast<float>(dstX + size) / static_cast<float>(atlasW),
            .v1 = static_cast<float>(dstY + size) / static_cast<float>(atlasH),
        };
    }

    GLuint tex = 0;
    glGenTextures(1, &tex);
    if (tex == 0) return false;

    GLint prevUnpack = 4;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevUnpack);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(
        GL_TEXTURE_2D,
        0,
        GL_R8,
        atlasW,
        atlasH,
        0,
        GL_RED,
        GL_UNSIGNED_BYTE,
        pixels.data()
    );
    glBindTexture(GL_TEXTURE_2D, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, prevUnpack);

    textureId_ = tex;
    iconPixelSize_ = size;
    return true;
}

void IconAtlas::shutdown() noexcept {
    if (textureId_ != 0) {
        glDeleteTextures(1, &textureId_);
        textureId_ = 0;
    }
    iconPixelSize_ = 0;
}

IconUv IconAtlas::uv(IconId id) const noexcept {
    const auto idx = static_cast<std::size_t>(id);
    if (idx >= kIconCount) return {};
    return uvs_[idx];
}

void IconAtlas::drawIcon(
    QuadBatch& batch,
    IconId id,
    float left,
    float bottom,
    float right,
    float top,
    float r,
    float g,
    float b,
    float coverage
) const noexcept {
    if (textureId_ == 0) return;
    const IconUv rect = uv(id);
    batch.addTexturedQuad(
        left, bottom, right, top,
        rect.u0, rect.v0, rect.u1, rect.v1,
        r, g, b,
        textureId_,
        coverage
    );
}

void IconAtlas::drawInSlot(QuadBatch& batch, IconId id, RectPx slot, int viewportW, int viewportH,
                           ColorRgb colour) const noexcept {
    const float size = static_cast<float>(iconPixelSize_);
    if (textureId_ == 0 || size <= 0.0f) return;
    const RectPx r{
        std::floor(slot.x + (slot.w - size) * 0.5f),
        std::floor(slot.y + (slot.h - size) * 0.5f),
        size, size};
    const RectNdc ndc = toNdc(r, viewportW, viewportH);
    drawIcon(batch, id, ndc.left, ndc.bottom, ndc.right, ndc.top, colour.r, colour.g, colour.b);
}

void IconAtlas::drawInSlot(QuadBatch& batch, IconId id, RectPx slot, RectPx clip, int viewportW,
                           int viewportH, ColorRgb colour) const noexcept {
    const float size = static_cast<float>(iconPixelSize_);
    if (textureId_ == 0 || size <= 0.0f) return;
    const float x = std::floor(slot.x + (slot.w - size) * 0.5f);
    const float y = std::floor(slot.y + (slot.h - size) * 0.5f);

    // The part of the icon that is inside the clip rectangle.
    const float x0 = std::max(x, clip.x);
    const float y0 = std::max(y, clip.y);
    const float x1 = std::min(x + size, clip.x + clip.w);
    const float y1 = std::min(y + size, clip.y + clip.h);
    if (x1 <= x0 || y1 <= y0) return;

    // Cut the same fraction off the texture coordinates (v0 is the top of the icon, as in drawIcon).
    const IconUv t = uv(id);
    const float du = (t.u1 - t.u0) / size;
    const float dv = (t.v1 - t.v0) / size;
    const RectNdc ndc = toNdc(RectPx{x0, y0, x1 - x0, y1 - y0}, viewportW, viewportH);
    batch.addTexturedQuad(
        ndc.left, ndc.bottom, ndc.right, ndc.top,
        t.u0 + (x0 - x) * du, t.v0 + (y0 - y) * dv,
        t.u0 + (x1 - x) * du, t.v0 + (y1 - y) * dv,
        colour.r, colour.g, colour.b,
        textureId_);
}

} // namespace aura::ui

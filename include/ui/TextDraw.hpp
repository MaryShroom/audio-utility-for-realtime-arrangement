#pragma once

#include "ui/FontAtlas.hpp"
#include "ui/Layout2D.hpp"
#include "ui/QuadBatch.hpp"

#include <algorithm>
#include <vector>

namespace aura::ui {

// Draws a line of text into the batch. penX is the left edge, baselineY is the line the letters sit on.
// If `clip` is given, only the part of each letter inside it is drawn.
inline void emitTextPx(
    QuadBatch& batch,
    const FontAtlas& atlas,
    const char* text,
    float penX,
    float baselineY,
    int viewportW,
    int viewportH,
    float r,
    float g,
    float b,
    std::vector<GlyphQuadPx>& scratch,
    const RectPx* clip = nullptr
) noexcept {
    if (!atlas.isValid() || !text || text[0] == '\0') return;

    scratch.clear();
    atlas.buildQuads(text, penX, baselineY, scratch);

    for (const GlyphQuadPx& q : scratch) {
        RectPx rect = q.rect;
        float u0 = q.u0;
        float v0 = q.v0;
        float u1 = q.u1;
        float v1 = q.v1;

        if (clip != nullptr) {
            if (rect.w <= 0.0f || rect.h <= 0.0f) continue;
            const float x0 = std::max(rect.x, clip->x);
            const float y0 = std::max(rect.y, clip->y);
            const float x1 = std::min(rect.x + rect.w, clip->x + clip->w);
            const float y1 = std::min(rect.y + rect.h, clip->y + clip->h);
            if (x1 <= x0 || y1 <= y0) continue;

            // Cut the letter's picture (UV) by the same amount as its rectangle.
            const float du = (q.u1 - q.u0) / rect.w;
            const float dv = (q.v1 - q.v0) / rect.h;
            u0 = q.u0 + (x0 - rect.x) * du;
            u1 = q.u0 + (x1 - rect.x) * du;
            v0 = q.v0 + (y0 - rect.y) * dv;
            v1 = q.v0 + (y1 - rect.y) * dv;
            rect = RectPx{x0, y0, x1 - x0, y1 - y0};
        }

        const RectPx clamped = sanitizeRectPx(rect, viewportW, viewportH);
        if (clamped.w <= 0.0f || clamped.h <= 0.0f) continue;

        const RectNdc ndc = toNdc(clamped, viewportW, viewportH);
        batch.addTexturedQuad(
            ndc.left, ndc.bottom, ndc.right, ndc.top,
            u0, v0, u1, v1,
            r, g, b,
            static_cast<GLuint>(atlas.textureId())
        );
    }
}

} // namespace aura::ui

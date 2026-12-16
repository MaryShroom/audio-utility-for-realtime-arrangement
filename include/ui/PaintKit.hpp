#pragma once

// Small pixel-painting helpers shared by the piano roll and the bottom panel.
// Same idea as the helpers inside TimelineWidget.cpp (which keeps its own copy for now).

#include "ui/Layout2D.hpp"
#include "ui/QuadBatch.hpp"
#include "ui/FontAtlas.hpp"
#include "ui/TextDraw.hpp"
#include "ui/AuraTheme.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace aura::ui::paintkit {

inline bool intersect(RectPx a, RectPx b, RectPx& out) noexcept {
    const float x0 = std::max(a.x, b.x);
    const float y0 = std::max(a.y, b.y);
    const float x1 = std::min(a.x + a.w, b.x + b.w);
    const float y1 = std::min(a.y + a.h, b.y + b.h);
    if (x1 <= x0 || y1 <= y0) return false;
    out = RectPx{x0, y0, x1 - x0, y1 - y0};
    return true;
}

struct Painter {
    QuadBatch& batch;
    int vw;
    int vh;

    // Solid rectangle snapped to whole pixels, cut off at `clip`.
    void fill(RectPx r, const RectPx& clip, ColorRgb c) const noexcept {
        const float x0 = std::floor(r.x);
        const float y0 = std::floor(r.y);
        const float x1 = std::floor(r.x + r.w + 0.5f);
        const float y1 = std::floor(r.y + r.h + 0.5f);
        RectPx cut{};
        if (!intersect(RectPx{x0, y0, x1 - x0, y1 - y0}, clip, cut)) return;
        const RectNdc ndc = toNdc(cut, vw, vh);
        batch.addQuad(ndc.left, ndc.bottom, ndc.right, ndc.top, c.r, c.g, c.b);
    }

    // 1px border; each edge is cut separately so half hidden boxes only show visible edges.
    void outline(RectPx r, const RectPx& clip, ColorRgb c) const noexcept {
        if (r.w <= 0.0f || r.h <= 0.0f) return;
        const float xLeft = std::floor(r.x);
        const float xRight = std::floor(r.x + r.w - 1.0f);
        const float yTop = std::floor(r.y);
        const float yBottom = std::floor(r.y + r.h - 1.0f);

        fill(RectPx{xLeft, yTop, std::max(0.0f, xRight - xLeft + 1.0f), 1.0f}, clip, c);
        if (yBottom > yTop) {
            fill(RectPx{xLeft, yBottom, std::max(0.0f, xRight - xLeft + 1.0f), 1.0f}, clip, c);
        }
        const float innerY = yTop + 1.0f;
        const float innerH = std::max(0.0f, yBottom - innerY);
        if (innerH > 0.0f) {
            fill(RectPx{xLeft, innerY, 1.0f, innerH}, clip, c);
            if (xRight > xLeft) fill(RectPx{xRight, innerY, 1.0f, innerH}, clip, c);
        }
    }

    void hLine(float x, float y, float w, const RectPx& clip, ColorRgb c) const noexcept {
        fill(RectPx{x, y, w, 1.0f}, clip, c);
    }
    void vLine(float x, float y, float h, const RectPx& clip, ColorRgb c) const noexcept {
        fill(RectPx{x, y, 1.0f, h}, clip, c);
    }
};

struct TextPainter {
    const Painter& paint;
    const FontAtlas& font;
    std::vector<GlyphQuadPx>& scratch;

    void text(const char* s, float x, float top, const RectPx& clip, ColorRgb c) const noexcept {
        if (!font.isValid() || !s || s[0] == '\0') return;
        emitTextPx(paint.batch, font, s, x, top + font.ascent(), paint.vw, paint.vh, c.r, c.g, c.b, scratch, &clip);
    }

    void centred(const char* s, RectPx area, const RectPx& clip, ColorRgb c) const noexcept {
        if (!font.isValid() || !s || s[0] == '\0') return;
        const float w = font.measureTextWidth(s);
        const float lineH = font.ascent() - font.descent();
        text(s, std::floor(area.x + (area.w - w) / 2.0f), std::floor(area.y + (area.h - lineH) / 2.0f), clip, c);
    }
};

} // namespace aura::ui::paintkit

#pragma once

#include "ui/FontAtlas.hpp"
#include "ui/Layout2D.hpp"
#include "ui/QuadBatch.hpp"

#include <algorithm>
#include <vector>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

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

enum class EllipsisMode {
    End,
    Middle,
};

inline std::string fitTextEllipsis(
    const FontAtlas& font,
    std::string_view text,
    float maxWidthPx,
    EllipsisMode mode = EllipsisMode::End,
    std::string_view ellipsis = ".."
) {
    if (text.empty() || maxWidthPx <= 0.0f) return {};

    std::string full(text);
    if (!font.isValid()) return full;
    if (font.measureTextWidth(full.c_str()) <= maxWidthPx) return full;

    const std::string ell(ellipsis);
    const float ellW = ell.empty() ? 0.0f : font.measureTextWidth(ell.c_str());
    if (ellW > maxWidthPx) return {};

    if (mode == EllipsisMode::End) {
        std::size_t len = text.size();
        std::string candidate;
        while (len > 0) {
            candidate.assign(text.substr(0, len));
            candidate.append(ell);
            if (font.measureTextWidth(candidate.c_str()) <= maxWidthPx) {
                return candidate;
            }
            --len;
        }
        return ellW <= maxWidthPx ? ell : std::string{};
    }

    // Middle truncation: keep balanced prefix and suffix around the ellipsis
    const std::size_t n = text.size();
    std::string best = (ellW <= maxWidthPx) ? ell : std::string{};
    std::size_t bestKept = 0;

    for (std::size_t keep = 1; keep <= n; ++keep) {
        // Slightly favor suffix on odd lengths so endings like "_01" or ".wav" stay clear
        const std::size_t suffixLen = keep / 2;
        const std::size_t prefixLen = keep - suffixLen;

        std::string candidate;
        candidate.reserve(prefixLen + ell.size() + suffixLen);
        candidate.append(text.substr(0, prefixLen));
        candidate.append(ell);
        if (suffixLen > 0)
            candidate.append(text.substr(n - suffixLen, suffixLen));

        if (font.measureTextWidth(candidate.c_str()) <= maxWidthPx) {
            if (keep > bestKept) {
                bestKept = keep;
                best = std::move(candidate);
            }
        }
    }

    return best;
}

} // namespace aura::ui

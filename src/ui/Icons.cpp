#include "ui/Icons.hpp"
#include "ui/QuadBatch.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace aura::ui {

    namespace {

        struct Pt {
            float x;
            float y;
        };

        bool isValidSlot(RectPx slot, int viewportW, int viewportH) noexcept {
            return viewportW > 0 && viewportH > 0 && slot.w > 1.0f && slot.h > 1.0f;
        }

        // One shared glyph size so play, pause and stop look equally big. Always even, so the
        // glyph can be centred on whole pixels.
        float glyphSize(RectPx slot) noexcept {
            const float s = std::round(std::clamp(std::min(slot.w, slot.h) * 0.48f, 8.0f, 16.0f));
            return 2.0f * std::round(s * 0.5f);
        }

        Pt intersect(Pt p1, Pt d1, Pt p2, Pt d2) noexcept {
            const float den = d1.x * d2.y - d1.y * d2.x;
            if (std::fabs(den) < 1e-6f) return p1;
            const float t = ((p2.x - p1.x) * d2.y - (p2.y - p1.y) * d2.x) / den;
            return Pt{p1.x + d1.x * t, p1.y + d1.y * t};
        }

        // Triangle with soft (anti-aliased) edges. Edges whose `soft` flag is false stay hard, so a
        // vertical or horizontal edge keeps landing exactly on a pixel boundary instead of blurring.
        void emitSoftTriangle(
            QuadBatch& batch,
            const std::array<Pt, 3>& v,
            const std::array<bool, 3>& soft,
            int viewportW,
            int viewportH,
            IconStyle style
        ) noexcept {
            constexpr float kHalf = 0.5f;  // half of the 1 px feather

            const Pt centre{(v[0].x + v[1].x + v[2].x) / 3.0f, (v[0].y + v[1].y + v[2].y) / 3.0f};

            std::array<Pt, 3> dir{};   // edge i runs from v[i] to v[i+1]
            std::array<Pt, 3> nrm{};   // outward unit normal of edge i
            for (std::size_t i = 0; i < 3; ++i) {
                const Pt a = v[i];
                const Pt b = v[(i + 1) % 3];
                const float dx = b.x - a.x;
                const float dy = b.y - a.y;
                const float len = std::max(1e-6f, std::sqrt(dx * dx + dy * dy));
                dir[i] = Pt{dx / len, dy / len};
                Pt n{dir[i].y, -dir[i].x};
                const Pt mid{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
                if ((mid.x - centre.x) * n.x + (mid.y - centre.y) * n.y < 0.0f) {
                    n = Pt{-n.x, -n.y};
                }
                nrm[i] = n;
            }

            auto lineAt = [&](std::size_t i, float offset) noexcept {
                return Pt{v[i].x + nrm[i].x * offset, v[i].y + nrm[i].y * offset};
            };

            // Vertex k joins edge k-1 and edge k.
            std::array<Pt, 3> core{};
            std::array<Pt, 3> outer{};
            for (std::size_t k = 0; k < 3; ++k) {
                const std::size_t prev = (k + 2) % 3;
                const float offPrev = soft[prev] ? kHalf : 0.0f;
                const float offCur = soft[k] ? kHalf : 0.0f;
                core[k] = intersect(lineAt(prev, -offPrev), dir[prev], lineAt(k, -offCur), dir[k]);
                outer[k] = intersect(lineAt(prev, +offPrev), dir[prev], lineAt(k, +offCur), dir[k]);
            }

            const float invW = 2.0f / static_cast<float>(viewportW);
            const float invH = 2.0f / static_cast<float>(viewportH);
            auto nx = [&](float px) noexcept { return px * invW - 1.0f; };
            auto ny = [&](float py) noexcept { return 1.0f - py * invH; };

            batch.addTriangle(
                nx(core[0].x), ny(core[0].y),
                nx(core[1].x), ny(core[1].y),
                nx(core[2].x), ny(core[2].y),
                style.r, style.g, style.b
            );

            for (std::size_t i = 0; i < 3; ++i) {
                if (!soft[i]) continue;
                const std::size_t j = (i + 1) % 3;
                batch.addTriangleCoverage(
                    nx(core[i].x), ny(core[i].y), 1.0f,
                    nx(core[j].x), ny(core[j].y), 1.0f,
                    nx(outer[j].x), ny(outer[j].y), 0.0f,
                    style.r, style.g, style.b
                );
                batch.addTriangleCoverage(
                    nx(core[i].x), ny(core[i].y), 1.0f,
                    nx(outer[j].x), ny(outer[j].y), 0.0f,
                    nx(outer[i].x), ny(outer[i].y), 0.0f,
                    style.r, style.g, style.b
                );
            }
        }

        // A stroke whose ends are pushed `extend` px further out, so two strokes meeting at a
        // corner overlap into a clean point instead of leaving a notch.
        void strokePx(
            QuadBatch& batch, Pt a, Pt b, float thickness, float extendA, float extendB,
            RectPx clip, int viewportW, int viewportH, IconStyle style
        ) noexcept {
            const float dx = b.x - a.x;
            const float dy = b.y - a.y;
            const float len = std::max(1e-6f, std::sqrt(dx * dx + dy * dy));
            const Pt u{dx / len, dy / len};
            emitClippedLinePx(
                batch,
                a.x - u.x * extendA, a.y - u.y * extendA,
                b.x + u.x * extendB, b.y + u.y * extendB,
                thickness, clip, viewportW, viewportH,
                style.r, style.g, style.b
            );
        }

    } // namespace

    void drawPlayIcon(
        QuadBatch& batch, RectPx slot, int viewportW, int viewportH, IconStyle style
    ) noexcept {
        if (!isValidSlot(slot, viewportW, viewportH)) return;

        const float h = glyphSize(slot);
        const float w = std::min(std::round(h * 0.86f), std::max(1.0f, slot.w - 2.0f));
        // A triangle's weight sits left of its box, so nudge it right to look centred,
        // while keeping the glyph inside the slot.
        const float idealLeft = std::round(slot.x + (slot.w - w) * 0.5f + w * 0.1f);
        const float maxLeft = slot.x + slot.w - w;
        const float left = std::clamp(idealLeft, slot.x, std::max(slot.x, maxLeft));
        const float top = std::round(slot.y + (slot.h - h) * 0.5f);

        emitSoftTriangle(
            batch,
            {Pt{left, top}, Pt{left, top + h}, Pt{left + w, top + h * 0.5f}},
            {false, true, true},   // the vertical left edge stays pixel-sharp
            viewportW, viewportH, style
        );
    }

    void drawPauseIcon(
        QuadBatch& batch, RectPx slot, int viewportW, int viewportH, IconStyle style
    ) noexcept {
        if (!isValidSlot(slot, viewportW, viewportH)) return;

        const float h = glyphSize(slot);
        const float barW = std::max(2.0f, std::round(h * 0.30f));
        const float gap = std::max(2.0f, std::round(h * 0.26f));
        const float totalW = barW * 2.0f + gap;

        const float x = std::round(slot.x + (slot.w - totalW) * 0.5f);
        const float y = std::round(slot.y + (slot.h - h) * 0.5f);

        addRectPx(batch, RectPx{x, y, barW, h}, viewportW, viewportH, style.r, style.g, style.b);
        addRectPx(batch, RectPx{x + barW + gap, y, barW, h}, viewportW, viewportH, style.r, style.g, style.b);
    }

    void drawStopIcon(
        QuadBatch& batch, RectPx slot, int viewportW, int viewportH, IconStyle style
    ) noexcept {
        if (!isValidSlot(slot, viewportW, viewportH)) return;

        // Slightly smaller than the play/pause height: a solid square looks bigger than a triangle.
        const float side = std::max(6.0f, glyphSize(slot) - 2.0f);
        const float x = std::round(slot.x + (slot.w - side) * 0.5f);
        const float y = std::round(slot.y + (slot.h - side) * 0.5f);

        addRectPx(batch, RectPx{x, y, side, side}, viewportW, viewportH, style.r, style.g, style.b);
    }

    void drawAutomationIcon(QuadBatch& batch, RectPx slot, int viewportW, int viewportH, IconStyle style) noexcept {
        if (!isValidSlot(slot, viewportW, viewportH)) return;

        const float w = std::clamp(slot.w * 0.55f, 10.0f, 22.0f);
        const float h = std::clamp(slot.h * 0.40f, 8.0f, 14.0f);
        const float x0 = std::round(slot.x + (slot.w - w) * 0.5f) - 0.5f;
        const float y0 = std::round(slot.y + (slot.h - h) * 0.5f) - 0.5f;

        // Four nodes of a curve: low, high, middle, high-ish.
        const Pt p[4] = {{x0, y0 + h}, {x0 + w * 0.33f, y0}, {x0 + w * 0.66f, y0 + h * 0.65f}, {x0 + w, y0 + h * 0.15f}};
        const RectPx clip{slot.x + 1.0f, slot.y + 1.0f, slot.w - 2.0f, slot.h - 2.0f};
        for (int i = 0; i < 3; ++i) strokePx(batch, p[i], p[i + 1], 1.6f, 0.5f, 0.5f, clip, viewportW, viewportH, style);
        for (const Pt& n : p) {
            addRectPx(batch, RectPx{std::round(n.x) - 1.0f, std::round(n.y) - 1.0f, 3.0f, 3.0f}, viewportW, viewportH,
                      style.r, style.g, style.b);
        }
    }

    void drawPianoIcon(QuadBatch& batch, RectPx slot, int viewportW, int viewportH, IconStyle style) noexcept {
        if (!isValidSlot(slot, viewportW, viewportH)) return;

        const float w = 2.0f * std::round(std::clamp(slot.w * 0.30f, 6.0f, 11.0f)) + 1.0f;   // odd: a divider in the middle of each key
        const float h = std::round(std::clamp(slot.h * 0.42f, 9.0f, 14.0f));
        const float x0 = std::round(slot.x + (slot.w - w) * 0.5f);
        const float y0 = std::round(slot.y + (slot.h - h) * 0.5f);
        const auto rect = [&](float x, float y, float rw, float rh) {
            addRectPx(batch, RectPx{x, y, rw, rh}, viewportW, viewportH, style.r, style.g, style.b);
        };
        rect(x0, y0, w, 1.0f);                 // outline
        rect(x0, y0 + h - 1.0f, w, 1.0f);
        rect(x0, y0, 1.0f, h);
        rect(x0 + w - 1.0f, y0, 1.0f, h);
        const float third = (w - 1.0f) / 3.0f;
        for (int i = 1; i <= 2; ++i) {         // white-key dividers, with a black key on top
            const float dx = std::round(x0 + third * static_cast<float>(i));
            rect(dx, y0 + h * 0.55f, 1.0f, h * 0.45f);
            rect(dx - 1.0f, y0, 3.0f, std::round(h * 0.55f));
        }
    }

    void drawMetronomeIcon(
        QuadBatch& batch, RectPx slot, int viewportW, int viewportH, bool swing, IconStyle style
    ) noexcept {
        if (!isValidSlot(slot, viewportW, viewportH)) return;

        const float h = 2.0f * std::round(std::clamp(slot.h * 0.28f, 6.0f, 12.0f));   // body height
        const float baseW = 2.0f * std::round(h * 0.40f) + 2.0f;
        const float topW = std::max(2.0f, std::round(baseW * 0.50f));

        // +0.5 puts 1-2 px strokes on pixel centres so they do not smear over two rows/columns.
        const float cx = std::round(slot.x + slot.w * 0.5f) - 0.5f;
        const float top = std::round(slot.y + (slot.h - h) * 0.5f) - 0.5f;
        const float bottom = top + h;

        const RectPx clip{slot.x + 1.0f, slot.y + 1.0f, slot.w - 2.0f, slot.h - 2.0f};
        constexpr float kLine = 1.6f;

        const Pt tl{cx - topW * 0.5f, top};
        const Pt tr{cx + topW * 0.5f, top};
        const Pt br{cx + baseW * 0.5f, bottom};
        const Pt bl{cx - baseW * 0.5f, bottom};

        // Tapered body, drawn as an outline so it matches the rest of the line-art UI.
        strokePx(batch, tl, bl, kLine, 0.5f, 0.5f, clip, viewportW, viewportH, style);
        strokePx(batch, tr, br, kLine, 0.5f, 0.5f, clip, viewportW, viewportH, style);

        // The foot is axis-aligned, so draw it as a hard 2 px bar instead of a soft line,
        // clipped to `clip`.
        const float footY = std::round(bottom) - 1.0f;
        const float footL = std::round(bl.x) - 1.0f;
        const float footR = std::round(br.x) + 1.0f;
        const float fx0 = std::max(footL, clip.x);
        const float fy0 = std::max(footY, clip.y);
        const float fx1 = std::min(footR, clip.x + clip.w);
        const float fy1 = std::min(footY + 2.0f, clip.y + clip.h);
        if (fx1 > fx0 && fy1 > fy0) {
            addRectPx(batch, RectPx{fx0, fy0, fx1 - fx0, fy1 - fy0}, viewportW, viewportH,
                      style.r, style.g, style.b);
        }

        // Pendulum: pivots near the base and pokes out above the top.
        // The arm stays inside the body even when tilted, so the outline never gets crossed.
        const float angle = swing ? 0.20f : 0.0f;
        const Pt pivot{cx, bottom - 2.0f};
        const float armLen = h * 0.90f;
        const Pt tip{pivot.x + std::sin(angle) * armLen, pivot.y - std::cos(angle) * armLen};
        strokePx(batch, pivot, tip, kLine, 0.0f, 0.0f, clip, viewportW, viewportH, style);

        // Weight sliding on the arm.
        const float at = 0.62f;
        const Pt bob{pivot.x + (tip.x - pivot.x) * at, pivot.y + (tip.y - pivot.y) * at};
        emitClippedCirclePx(batch, bob.x, bob.y, 2.1f, clip, viewportW, viewportH,
                            style.r, style.g, style.b, 16);
    }

    void drawChevronIcon(
        QuadBatch& batch, RectPx slot, int viewportW, int viewportH, ChevronDir dir, IconStyle style
    ) noexcept {
        if (!isValidSlot(slot, viewportW, viewportH)) return;

        // `along` points where the arrow points; `across` runs through the two wings.
        Pt along{0.0f, 1.0f};
        switch (dir) {
            case ChevronDir::Up:    along = Pt{0.0f, -1.0f}; break;
            case ChevronDir::Down:  along = Pt{0.0f, 1.0f};  break;
            case ChevronDir::Left:  along = Pt{-1.0f, 0.0f}; break;
            case ChevronDir::Right: along = Pt{1.0f, 0.0f};  break;
        }
        const Pt across{-along.y, along.x};

        const float wing = std::round(std::clamp(std::min(slot.w, slot.h) * 0.30f, 3.0f, 6.0f));
        const float depth = wing;   // 45 degree arms
        const float thick = 1.8f;

        const Pt c{std::round(slot.x + slot.w * 0.5f), std::round(slot.y + slot.h * 0.5f)};
        // Shift half the depth back so the visual centre (not the tip) sits in the slot centre.
        const Pt tip{c.x + along.x * depth * 0.5f, c.y + along.y * depth * 0.5f};
        const Pt w1{c.x - along.x * depth * 0.5f + across.x * wing, c.y - along.y * depth * 0.5f + across.y * wing};
        const Pt w2{c.x - along.x * depth * 0.5f - across.x * wing, c.y - along.y * depth * 0.5f - across.y * wing};

        const RectPx clip{slot.x, slot.y, slot.w, slot.h};
        const float ext = thick * 0.5f;   // overlap the arms at the tip into a clean point
        strokePx(batch, w1, tip, thick, 0.0f, ext, clip, viewportW, viewportH, style);
        strokePx(batch, w2, tip, thick, 0.0f, ext, clip, viewportW, viewportH, style);
    }

    void drawThemeIcon(
        QuadBatch& batch, RectPx slot, int viewportW, int viewportH, IconStyle style
    ) noexcept {
        if (!isValidSlot(slot, viewportW, viewportH)) return;

        constexpr int kSize = 12;   // the disc is 12 x 12 px
        const float x = std::round(slot.x + (slot.w - static_cast<float>(kSize)) * 0.5f);
        const float y = std::round(slot.y + (slot.h - static_cast<float>(kSize)) * 0.5f);
        const float r = static_cast<float>(kSize) * 0.5f;

        for (int row = 0; row < kSize; ++row) {
            // Half the width of the circle at this row's middle.
            const float dy = static_cast<float>(row) + 0.5f - r;
            const float half = std::sqrt(std::max(0.0f, r * r - dy * dy));
            const float left = std::round(r - half);
            const float right = std::round(r + half);
            if (right - left < 1.0f) continue;
            const float rowY = y + static_cast<float>(row);
            // Outline: the two ends of the row (the whole row at the top and bottom).
            const bool cap = (row == 0 || row == kSize - 1);
            if (cap) {
                addRectPx(batch, RectPx{x + left, rowY, right - left, 1.0f}, viewportW, viewportH,
                          style.r, style.g, style.b);
            } else {
                addRectPx(batch, RectPx{x + left, rowY, 1.0f, 1.0f}, viewportW, viewportH,
                          style.r, style.g, style.b);
                addRectPx(batch, RectPx{x + right - 1.0f, rowY, 1.0f, 1.0f}, viewportW, viewportH,
                          style.r, style.g, style.b);
                // Right half filled.
                const float mid = std::round(r);
                if (right - 1.0f > mid) {
                    addRectPx(batch, RectPx{x + mid, rowY, right - 1.0f - mid, 1.0f}, viewportW, viewportH,
                              style.r, style.g, style.b);
                }
            }
        }
    }

    namespace {
        // The undo arrow on an 11 x 9 grid: head on the left, shaft, a turn, and a tail back.
        constexpr int kArrowPx[][2] = {
            {0, 3}, {1, 2}, {1, 3}, {1, 4}, {2, 1}, {2, 2}, {2, 3}, {2, 4}, {2, 5},   // head
            {3, 3}, {4, 3}, {5, 3}, {6, 3}, {7, 3}, {8, 3},                            // shaft
            {9, 4}, {10, 5}, {10, 6}, {9, 7},                                          // turn
            {8, 8}, {7, 8}, {6, 8}, {5, 8}, {4, 8}, {3, 8},                            // tail
        };

        void drawArrow(QuadBatch& batch, RectPx slot, int viewportW, int viewportH, IconStyle style,
                       bool mirror) noexcept {
            if (!isValidSlot(slot, viewportW, viewportH)) return;
            const float x = std::round(slot.x + (slot.w - 11.0f) * 0.5f);
            const float y = std::round(slot.y + (slot.h - 9.0f) * 0.5f);
            for (const auto& px : kArrowPx) {
                const float cx = static_cast<float>(mirror ? 10 - px[0] : px[0]);
                addRectPx(batch, RectPx{x + cx, y + static_cast<float>(px[1]), 1.0f, 1.0f}, viewportW, viewportH,
                          style.r, style.g, style.b);
            }
        }
    } // namespace

    void drawUndoIcon(QuadBatch& batch, RectPx slot, int viewportW, int viewportH, IconStyle style) noexcept {
        drawArrow(batch, slot, viewportW, viewportH, style, false);
    }

    void drawRedoIcon(QuadBatch& batch, RectPx slot, int viewportW, int viewportH, IconStyle style) noexcept {
        drawArrow(batch, slot, viewportW, viewportH, style, true);
    }

    void drawSettingsIcon(
        QuadBatch& batch, RectPx slot, int viewportW, int viewportH, IconStyle style
    ) noexcept {
        if (!isValidSlot(slot, viewportW, viewportH)) return;

        const float x = std::round(slot.x + (slot.w - 14.0f) * 0.5f);
        const float y = std::round(slot.y + (slot.h - 12.0f) * 0.5f);
        constexpr float kKnobX[3] = {8.0f, 2.0f, 6.0f};

        for (int i = 0; i < 3; ++i) {
            const float rowY = y + 1.0f + static_cast<float>(i) * 4.0f;
            addRectPx(batch, RectPx{x, rowY, 14.0f, 1.0f}, viewportW, viewportH,
                      style.r, style.g, style.b);
            addRectPx(batch, RectPx{x + kKnobX[i], rowY - 1.0f, 3.0f, 3.0f}, viewportW, viewportH,
                      style.r, style.g, style.b);
        }
    }

    void drawPanelToggleIcon(
        QuadBatch& batch, RectPx slot, int viewportW, int viewportH,
        PanelEdge edge, bool open, IconStyle style
    ) noexcept {
        if (!isValidSlot(slot, viewportW, viewportH)) return;

        constexpr float kW = 14.0f;
        constexpr float kH = 12.0f;
        constexpr float kStrip = 5.0f;   // thickness of the edge strip

        const float x = std::round(slot.x + (slot.w - kW) * 0.5f);
        const float y = std::round(slot.y + (slot.h - kH) * 0.5f);

        emitRectOutlinePx(batch, RectPx{x, y, kW, kH}, viewportW, viewportH, 1.0f,
                          style.r, style.g, style.b);

        // The strip lies inside the frame's 1 px border.
        RectPx strip{};
        RectPx divider{};
        switch (edge) {
            case PanelEdge::Left:
                strip = RectPx{x + 1.0f, y + 1.0f, kStrip - 1.0f, kH - 2.0f};
                divider = RectPx{x + kStrip, y + 1.0f, 1.0f, kH - 2.0f};
                break;
            case PanelEdge::Right:
                strip = RectPx{x + kW - kStrip, y + 1.0f, kStrip - 1.0f, kH - 2.0f};
                divider = RectPx{x + kW - kStrip - 1.0f, y + 1.0f, 1.0f, kH - 2.0f};
                break;
            case PanelEdge::Bottom:
                strip = RectPx{x + 1.0f, y + kH - kStrip + 1.0f, kW - 2.0f, kStrip - 2.0f};
                divider = RectPx{x + 1.0f, y + kH - kStrip, kW - 2.0f, 1.0f};
                break;
        }
        addRectPx(batch, open ? strip : divider, viewportW, viewportH, style.r, style.g, style.b);
    }

} // namespace aura::ui

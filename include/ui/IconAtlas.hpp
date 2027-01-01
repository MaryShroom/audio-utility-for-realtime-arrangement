#pragma once

// Icons rasterized into one texture. Owns a GL texture: build and shutdown need a current GL context.

#include "ui/AuraTheme.hpp"
#include "ui/IconData.hpp"
#include "ui/Layout2D.hpp"
#include "ui/QuadBatch.hpp"

#include <SDL2/SDL_opengl.h>
#include <array>
#include <cstddef>

namespace aura::ui {

struct IconUv {
    float u0{0.0f};
    float v0{0.0f};
    float u1{0.0f};
    float v1{0.0f};
};

class IconAtlas {
public:
    IconAtlas() = default;
    ~IconAtlas() noexcept;

    IconAtlas(const IconAtlas&) = delete;
    IconAtlas& operator=(const IconAtlas&) = delete;

    // Rasterizes all IconId entries at `iconPixelSize` (with 8x8 AA) into one GL_RED atlas.
    // Call on startup and whenever window DPI / UI scale changes.
    bool build(int iconPixelSize) noexcept;
    void shutdown() noexcept;

    [[nodiscard]] GLuint textureId() const noexcept { return textureId_; }
    [[nodiscard]] int iconPixelSize() const noexcept { return iconPixelSize_; }
    [[nodiscard]] IconUv uv(IconId id) const noexcept;

    // Convenience helper matching QuadBatch::addTexturedQuad NDC coordinates.
    void drawIcon(
        QuadBatch& batch,
        IconId id,
        float left,
        float bottom,
        float right,
        float top,
        float r,
        float g,
        float b,
        float coverage = 1.0f
    ) const noexcept;

    // Draws icon `id` in one colour, centred in `slot`, at its baked size on whole pixels (so it stays
    // sharp). Pixel coordinates; this is what the buttons use.
    void drawInSlot(QuadBatch& batch, IconId id, RectPx slot, int viewportW, int viewportH,
                    ColorRgb colour) const noexcept;

    // Same, but only the part inside `clip` is drawn (a list row that is half scrolled out of view).
    void drawInSlot(QuadBatch& batch, IconId id, RectPx slot, RectPx clip, int viewportW, int viewportH,
                    ColorRgb colour) const noexcept;

private:
    static constexpr std::size_t kIconCount = static_cast<std::size_t>(IconId::Count);

    GLuint textureId_{0};
    int iconPixelSize_{0};
    std::array<IconUv, kIconCount> uvs_{};
};

} // namespace aura::ui

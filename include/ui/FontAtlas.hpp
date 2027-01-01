#pragma once

// Baked ASCII glyph texture. Owns a GL texture: bake and destroy need a current GL context.

#include "ui/Layout2D.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace aura::ui {

struct BakedGlyph {
    float u0{0.0f};
    float v0{0.0f};
    float u1{0.0f};
    float v1{0.0f};
    float xOff{0.0f};
    float yOff{0.0f};
    float width{0.0f};
    float height{0.0f};
    float xAdvance{0.0f};
    bool valid{false};
};

struct GlyphQuadPx {
    RectPx rect{};
    float u0{0.0f};
    float v0{0.0f};
    float u1{0.0f};
    float v1{0.0f};
};

class FontAtlas {
public:
    static constexpr int kFirstChar = 32;
    static constexpr int kNumChars = 96; // Printable ASCII 32..127

    FontAtlas() = default;
    ~FontAtlas() noexcept;

    FontAtlas(const FontAtlas&) = delete;
    FontAtlas& operator=(const FontAtlas&) = delete;

    FontAtlas(FontAtlas&& other) noexcept;
    FontAtlas& operator=(FontAtlas&& other) noexcept;

    bool bakeFromFile(
        const std::string& ttfPath,
        float pixelHeight,
        int atlasWidth = 512,
        int atlasHeight = 512
    );

    void destroy() noexcept;

    [[nodiscard]] bool isValid() const noexcept { return textureId_ != 0 && !glyphs_.empty(); }
    [[nodiscard]] unsigned int textureId() const noexcept { return textureId_; }
    [[nodiscard]] int atlasWidth() const noexcept { return atlasWidth_; }
    [[nodiscard]] int atlasHeight() const noexcept { return atlasHeight_; }
    [[nodiscard]] float pixelHeight() const noexcept { return pixelHeight_; }
    [[nodiscard]] float ascent() const noexcept { return ascent_; }
    [[nodiscard]] float descent() const noexcept { return descent_; }
    [[nodiscard]] float lineAdvance() const noexcept { return lineAdvance_; }

    [[nodiscard]] const BakedGlyph* glyphFor(char ch) const noexcept;
    [[nodiscard]] float measureTextWidth(const char* text) const noexcept;

    // Appends pixel-space glyph quads into outQuads; returns total pen advance in pixels.
    float buildQuads(
        const char* text,
        float penX,
        float baselineY,
        std::vector<GlyphQuadPx>& outQuads
    ) const noexcept;

private:
    unsigned int textureId_{0};
    int atlasWidth_{0};
    int atlasHeight_{0};
    float pixelHeight_{16.0f};
    float ascent_{0.0f};
    float descent_{0.0f};
    float lineAdvance_{0.0f};
    std::vector<BakedGlyph> glyphs_{};
};

} // namespace aura::ui

#include "ui/FontAtlas.hpp"

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

#include <SDL2/SDL_opengl.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <vector>

namespace aura::ui {

FontAtlas::~FontAtlas() noexcept {
    destroy();
}

FontAtlas::FontAtlas(FontAtlas&& other) noexcept
    : textureId_(other.textureId_),
      atlasWidth_(other.atlasWidth_),
      atlasHeight_(other.atlasHeight_),
      pixelHeight_(other.pixelHeight_),
      ascent_(other.ascent_),
      descent_(other.descent_),
      lineAdvance_(other.lineAdvance_),
      glyphs_(std::move(other.glyphs_)) {
    other.textureId_ = 0;
    other.atlasWidth_ = 0;
    other.atlasHeight_ = 0;
    other.ascent_ = 0.0f;
    other.descent_ = 0.0f;
    other.lineAdvance_ = 0.0f;
}

FontAtlas& FontAtlas::operator=(FontAtlas&& other) noexcept {
    if (this != &other) {
        destroy();
        textureId_ = other.textureId_;
        atlasWidth_ = other.atlasWidth_;
        atlasHeight_ = other.atlasHeight_;
        pixelHeight_ = other.pixelHeight_;
        ascent_ = other.ascent_;
        descent_ = other.descent_;
        lineAdvance_ = other.lineAdvance_;
        glyphs_ = std::move(other.glyphs_);

        other.textureId_ = 0;
        other.atlasWidth_ = 0;
        other.atlasHeight_ = 0;
        other.ascent_ = 0.0f;
        other.descent_ = 0.0f;
        other.lineAdvance_ = 0.0f;
    }
    return *this;
}

void FontAtlas::destroy() noexcept {
    if (textureId_ != 0) {
        glDeleteTextures(1, &textureId_);
        textureId_ = 0;
    }
    atlasWidth_ = 0;
    atlasHeight_ = 0;
    ascent_ = 0.0f;
    descent_ = 0.0f;
    lineAdvance_ = 0.0f;
    glyphs_.clear();
}

bool FontAtlas::bakeFromFile(
    const std::string& ttfPath,
    float pixelHeight,
    int atlasWidth,
    int atlasHeight
) {
    destroy();

    if (ttfPath.empty() || pixelHeight <= 1.0f || atlasWidth <= 0 || atlasHeight <= 0) {
        return false;
    }

    std::ifstream file(ttfPath, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        return false;
    }

    const std::streamoff endPos = file.tellg();
    if (endPos <= 0) {
        return false;
    }

    std::vector<unsigned char> ttfBuffer(static_cast<std::size_t>(endPos));
    file.seekg(0, std::ios::beg);
    if (!file.read(reinterpret_cast<char*>(ttfBuffer.data()), endPos)) {
        return false;
    }

    const int fontOffset = stbtt_GetFontOffsetForIndex(ttfBuffer.data(), 0);
    if (fontOffset < 0) {
        return false;
    }

    stbtt_fontinfo fontInfo{};
    if (stbtt_InitFont(&fontInfo, ttfBuffer.data(), fontOffset) == 0) {
        return false;
    }

    const float scale = stbtt_ScaleForPixelHeight(&fontInfo, pixelHeight);
    int rawAscent = 0;
    int rawDescent = 0;
    int rawLineGap = 0;
    stbtt_GetFontVMetrics(&fontInfo, &rawAscent, &rawDescent, &rawLineGap);

    std::vector<unsigned char> bitmap(
        static_cast<std::size_t>(atlasWidth) * static_cast<std::size_t>(atlasHeight),
        0u
    );
    std::vector<stbtt_bakedchar> baked(static_cast<std::size_t>(kNumChars));

    const int bakedRows = stbtt_BakeFontBitmap(
        ttfBuffer.data(),
        fontOffset,
        pixelHeight,
        bitmap.data(),
        atlasWidth,
        atlasHeight,
        kFirstChar,
        kNumChars,
        baked.data()
    );
    if (bakedRows <= 0) {
        return false;
    }

    unsigned int tex = 0;
    glGenTextures(1, &tex);
    if (tex == 0) {
        return false;
    }

    GLint prevUnpack = 4;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevUnpack);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(
        GL_TEXTURE_2D, 0, GL_RED, atlasWidth, atlasHeight, 0,
        GL_RED, GL_UNSIGNED_BYTE, bitmap.data()
    );
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    glPixelStorei(GL_UNPACK_ALIGNMENT, prevUnpack);

    glyphs_.resize(static_cast<std::size_t>(kNumChars));
    const float invW = 1.0f / static_cast<float>(atlasWidth);
    const float invH = 1.0f / static_cast<float>(atlasHeight);

    for (int i = 0; i < kNumChars; ++i) {
        const stbtt_bakedchar& b = baked[static_cast<std::size_t>(i)];
        BakedGlyph& g = glyphs_[static_cast<std::size_t>(i)];

        const float w = static_cast<float>(std::max<int>(0, b.x1 - b.x0));
        const float h = static_cast<float>(std::max<int>(0, b.y1 - b.y0));

        g.u0 = static_cast<float>(b.x0) * invW;
        g.v0 = static_cast<float>(b.y0) * invH;
        g.u1 = static_cast<float>(b.x1) * invW;
        g.v1 = static_cast<float>(b.y1) * invH;
        g.xOff = b.xoff;
        g.yOff = b.yoff;
        g.width = w;
        g.height = h;
        g.xAdvance = b.xadvance;
        g.valid = (w > 0.0f && h > 0.0f);
    }

    textureId_ = tex;
    atlasWidth_ = atlasWidth;
    atlasHeight_ = atlasHeight;
    pixelHeight_ = pixelHeight;
    ascent_ = static_cast<float>(rawAscent) * scale;
    descent_ = static_cast<float>(rawDescent) * scale;
    lineAdvance_ = static_cast<float>(rawAscent - rawDescent + rawLineGap) * scale;
    return true;
}

const BakedGlyph* FontAtlas::glyphFor(char ch) const noexcept {
    const int code = static_cast<unsigned char>(ch);
    if (code < kFirstChar || code >= kFirstChar + kNumChars) {
        return nullptr;
    }
    return &glyphs_[static_cast<std::size_t>(code - kFirstChar)];
}

float FontAtlas::measureTextWidth(const char* text) const noexcept {
    if (!isValid() || !text) {
        return 0.0f;
    }
    float width = 0.0f;
    for (const char* p = text; *p != '\0'; ++p) {
        const BakedGlyph* g = glyphFor(*p);
        if (g) {
            width += g->xAdvance;
        }
    }
    return width;
}

float FontAtlas::buildQuads(
    const char* text,
    float penX,
    float baselineY,
    std::vector<GlyphQuadPx>& outQuads
) const noexcept {
    if (!isValid() || !text) {
        return penX;
    }

    float x = penX;
    for (const char* p = text; *p != '\0'; ++p) {
        const BakedGlyph* g = glyphFor(*p);
        if (!g) {
            continue;
        }
        if (g->valid) {
            GlyphQuadPx quad{};
            quad.rect = RectPx{
                std::round(x + g->xOff),
                std::round(baselineY + g->yOff),
                g->width,
                g->height
            };
            quad.u0 = g->u0;
            quad.v0 = g->v0;
            quad.u1 = g->u1;
            quad.v1 = g->v1;
            outQuads.push_back(quad);
        }
        x += g->xAdvance;
    }
    return x;
}

} // namespace aura::ui

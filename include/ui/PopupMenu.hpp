#pragma once

#include "ui/FontAtlas.hpp"
#include "ui/Layout2D.hpp"
#include "ui/TextDraw.hpp"

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace aura::ui {

class QuadBatch;

struct PopupMenuItem {
    const char* label{""};
    bool enabled{true};
};

struct PopupMenuState {
    bool open{false};
};

// A small list of choices that opens from an anchor rectangle (a button, later a track name).
// Closes on a choice, on a click outside, or on Esc. Same pattern as SettingsDropdown:
// update() and render() share one geometry, and render() is called last in the frame.
class PopupMenu {
public:
    static constexpr std::size_t kMaxItems = 8;
    static constexpr float kItemH = 22.0f;
    static constexpr float kMinW = 150.0f;

    struct Geometry {
        RectPx panel{};
        std::array<RectPx, kMaxItems> items{};
        std::size_t count{0};
    };
    // Opens upward when the anchor is near the bottom of the window, downward otherwise.
    [[nodiscard]] static Geometry computeGeometry(RectPx anchor, std::size_t itemCount,
                                                  int viewportW, int viewportH) noexcept;

    // Clicking the anchor toggles the menu. Returns the index of the chosen item, or -1.
    static int update(PopupMenuState& state, const MouseInputState& mouse, RectPx anchor,
                      std::span<const PopupMenuItem> items, int viewportW, int viewportH) noexcept;

    // The anchor drawn as a button (inverted while the menu is open).
    static void renderButton(QuadBatch& batch, const PopupMenuState& state, const MouseInputState& mouse,
                             const FontAtlas& font, std::vector<GlyphQuadPx>& scratch,
                             const char* label, RectPx anchor, int viewportW, int viewportH) noexcept;

    // Needs batch.begin() beforehand.
    static void render(QuadBatch& batch, const MouseInputState& mouse,
                       const FontAtlas& font, std::vector<GlyphQuadPx>& scratch,
                       RectPx anchor, std::span<const PopupMenuItem> items,
                       int viewportW, int viewportH) noexcept;
};

} // namespace aura::ui

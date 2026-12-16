#pragma once

#include "ui/FontAtlas.hpp"
#include "ui/AuraTheme.hpp"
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
    bool checked{false};       // a small mark at the left (the current choice)
    bool hasSwatch{false};     // a colour square at the right
    ColorRgb swatch{};
    bool separatorAbove{false};  // a thin line above the item, to group the list
};

struct PopupMenuState {
    bool open{false};
    bool atCursor{false};   // opened by a right-click: hangs from (cx, cy) instead of the button
    float cx{0.0f};
    float cy{0.0f};
    bool below{false};      // a button menu that always hangs below its button
};

// A small list of choices that opens from an anchor rectangle (a button, later a track name).
// Closes on a choice, on a click outside, or on Esc. Same pattern as SettingsDropdown:
// update() and render() share one geometry, and render() is called last in the frame.
class PopupMenu {
public:
    static constexpr std::size_t kMaxItems = 10;
    static constexpr float kItemH = 22.0f;
    static constexpr float kMinW = 150.0f;

    struct Geometry {
        RectPx panel{};
        std::array<RectPx, kMaxItems> items{};
        std::size_t count{0};
    };
    // Opens upward when the anchor is near the bottom of the window, downward otherwise.
    [[nodiscard]] static Geometry computeGeometry(RectPx anchor, std::size_t itemCount,
                                                  int viewportW, int viewportH, bool below = false) noexcept;

    // Open at the mouse position (right-click). Opens downward; upward if there is no room.
    static void openAt(PopupMenuState& state, float x, float y) noexcept;

    // Where the menu hangs from: the cursor point if opened by right-click, else the button.
    [[nodiscard]] static RectPx anchorFor(const PopupMenuState& state, RectPx button) noexcept;

    // Clicking the anchor toggles the menu. Returns the index of the chosen item, or -1.
    static int update(PopupMenuState& state, const MouseInputState& mouse, RectPx anchor,
                      std::span<const PopupMenuItem> items, int viewportW, int viewportH) noexcept;

    // The anchor drawn as a button (inverted while the menu is open).
    static void renderButton(QuadBatch& batch, const PopupMenuState& state, const MouseInputState& mouse,
                             const FontAtlas& font, std::vector<GlyphQuadPx>& scratch,
                             const char* label, RectPx anchor, int viewportW, int viewportH) noexcept;

    // Needs batch.begin() beforehand.
    static void render(QuadBatch& batch, const PopupMenuState& state, const MouseInputState& mouse,
                       const FontAtlas& font, std::vector<GlyphQuadPx>& scratch,
                       RectPx button, std::span<const PopupMenuItem> items,
                       int viewportW, int viewportH) noexcept;
};

} // namespace aura::ui

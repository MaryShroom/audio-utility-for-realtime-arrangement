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
    // What update() returns when this item is chosen. -1: the item's number in its own list.
    int id{-1};
    const char* shortcut{""};  // dimmed text at the right ("Ctrl+D")
    // Not empty: choosing the item opens these in a menu to the right instead. The caller owns the
    // array; it only has to stay alive while the menu is open (build it every frame, like the rest).
    std::span<const PopupMenuItem> children{};
};

struct PopupMenuState {
    static constexpr int kMaxDepth = 3;   // the menu, a submenu, a submenu of that
    // One per open list. `open`: which item of this list has its submenu showing. `hot`: the
    // highlighted item (mouse or keys). `scroll`: pixels the list is scrolled, when it is too tall.
    struct Level {
        int open{-1};
        int hot{-1};
        float scroll{0.0f};
    };

    bool open{false};
    bool atCursor{false};   // opened by a right-click: hangs from (cx, cy) instead of the button
    float cx{0.0f};
    float cy{0.0f};
    bool below{false};      // a button menu that always hangs below its button
    std::array<Level, kMaxDepth> level{};
    float lastMx{-1.0f};    // to tell a moved mouse from one that is just resting on an item
    float lastMy{-1.0f};
};

// A list of choices that opens from an anchor rectangle (a button) or from the cursor. Items can
// open submenus, a list taller than the window scrolls (wheel or keys), and the arrow keys, Enter
// and Esc work. Closes on a choice, on a click outside, or on Esc.
// update() and render() share one layout, and render() is called last in the frame.
class PopupMenu {
public:
    // Size of the item arrays callers keep. The menu itself has no limit.
    static constexpr std::size_t kMaxItems = 10;
    static constexpr float kItemH = 22.0f;
    static constexpr float kMinW = 150.0f;

    // Where each open list is. depth = how many are showing (0: nothing to show).
    struct Layout {
        int depth{0};
        std::array<RectPx, PopupMenuState::kMaxDepth> panel{};
        std::array<std::span<const PopupMenuItem>, PopupMenuState::kMaxDepth> items{};
        std::array<float, PopupMenuState::kMaxDepth> scroll{};      // clamped
        std::array<float, PopupMenuState::kMaxDepth> maxScroll{};
    };
    [[nodiscard]] static Layout computeLayout(const PopupMenuState& state, RectPx anchor,
                                              std::span<const PopupMenuItem> items,
                                              int viewportW, int viewportH, const FontAtlas& font) noexcept;
    // The row of item i in list d (may be partly outside the panel when scrolled).
    [[nodiscard]] static RectPx itemRect(const Layout& layout, int d, std::size_t i) noexcept;

    // Open at the mouse position (right-click). Opens downward; upward if there is no room.
    static void openAt(PopupMenuState& state, float x, float y) noexcept;

    // Closes it from outside update() (a click on another window ...). Also forgets that it was opened
    // at the cursor: left set, the "+ Track" button would not open the menu any more.
    static void close(PopupMenuState& state) noexcept;

    // Where the menu hangs from: the cursor point if opened by right-click, else the button.
    [[nodiscard]] static RectPx anchorFor(const PopupMenuState& state, RectPx button) noexcept;

    // Clicking the anchor toggles the menu. Returns the chosen item's id (see PopupMenuItem::id), or -1.
    static int update(PopupMenuState& state, const MouseInputState& mouse, RectPx anchor,
                      std::span<const PopupMenuItem> items, int viewportW, int viewportH,
                      const FontAtlas& font) noexcept;

    // The anchor drawn as a button (inverted while the menu is open).
    static void renderButton(QuadBatch& batch, const PopupMenuState& state, const MouseInputState& mouse,
                             const FontAtlas& font, std::vector<GlyphQuadPx>& scratch,
                             const char* label, RectPx anchor, int viewportW, int viewportH,
                             bool enabled = true) noexcept;   // disabled: light text, no hover

    // Needs batch.begin() beforehand.
    static void render(QuadBatch& batch, const PopupMenuState& state, const MouseInputState& mouse,
                       const FontAtlas& font, std::vector<GlyphQuadPx>& scratch,
                       RectPx button, std::span<const PopupMenuItem> items,
                       int viewportW, int viewportH) noexcept;
};

} // namespace aura::ui

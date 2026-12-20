#pragma once

#include "ui/Layout2D.hpp"
#include "ui/FontAtlas.hpp"
#include "ui/IconAtlas.hpp"
#include "ui/TextDraw.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace aura::ui {

class QuadBatch;

// One line of the FILES list.
struct BrowserRow {
    std::string name;
    std::string path;
    bool isDir{false};
    int depth{0};
    std::uintmax_t bytes{0};
};

// What the browser remembers between frames. UiMain owns one.
struct BrowserState {
    enum class Tab : std::uint8_t { Files, Clips, Plugins };
    static constexpr int kTabCount = 3;

    Tab tab{Tab::Files};
    std::string root;                    // the folder the list starts in (empty: nothing to show)
    std::vector<std::string> expanded;   // full paths of the folders that are open
    std::vector<BrowserRow> rows;        // the visible lines, rebuilt by BrowserWidget::rescan
    float sinceScan{1000.0f};            // seconds since the last rescan
    float scrollY{0.0f};
    int selected{-1};                    // index into rows

    // Dragging a file out of the list.
    int pressRow{-1};
    float pressX{0.0f}, pressY{0.0f};
    bool dragging{false};
    std::string dragPath;
    std::string dragName;

    // Set for one frame when a drag is let go: UiMain decides what is under (dropX, dropY).
    bool dropReady{false};
    std::string dropPath;
    float dropX{0.0f}, dropY{0.0f};

    // Set for one frame when a project file (.aura) is double-clicked: UiMain opens it.
    bool openReady{false};
    std::string openPath;

    // A short message under the list ("Not a 48 kHz file", ...).
    std::string status;
    float statusSec{0.0f};

    void say(std::string text, float seconds = 4.0f) {
        status = std::move(text);
        statusSec = seconds;
    }
};

// The left panel's content: tabs (FILES / CLIPS / PLUGINS) and, under FILES, the .wav files of a folder.
// Drag a file out of the list to drop it on a lane of the timeline (UiMain does the drop).
class BrowserWidget {
public:
    static constexpr float kTabH = 20.0f;
    static constexpr float kRowH = 20.0f;
    static constexpr float kIndentPx = 12.0f;
    static constexpr float kTriSlotW = 10.0f;    // the open / closed triangle in front of a folder
    static constexpr float kTypeSlotW = 16.0f;   // the folder / file icon (files have no triangle but keep its space)
    static constexpr float kStatusH = 32.0f;   // two lines: long messages wrap
    static constexpr float kScrollbarW = 5.0f;
    static constexpr float kDragStartPx = 6.0f;
    static constexpr float kRescanSec = 1.5f;
    static constexpr std::size_t kMaxRows = 2000;   // a huge folder must not stall the UI

    // Rebuilds `rows` from the disk (folders first, then .wav files, both A-Z). Keeps the selection by path.
    static void rescan(BrowserState& s) noexcept;

    // Same strings the list shows, for tests.
    [[nodiscard]] static std::string sizeText(std::uintmax_t bytes);

    // `mouse` drives clicks and the wheel (it can be blanked while another panel is in front).
    // `rawMouse` is only for following a drag that left the panel. `body` is empty when the panel is hidden.
    static void update(BrowserState& s, const MouseInputState& mouse, const MouseInputState& rawMouse,
                       float dtSec, RectPx body) noexcept;

    [[nodiscard]] static RectPx tabRect(RectPx body, int tab) noexcept;
    [[nodiscard]] static RectPx listRect(RectPx body) noexcept;
    [[nodiscard]] static float maxScroll(const BrowserState& s, RectPx body) noexcept;

    void render(QuadBatch& batch, const BrowserState& s, const FontAtlas& font, const IconAtlas& icons,
                std::vector<GlyphQuadPx>& glyphScratch, RectPx body, int viewportW, int viewportH,
                ScissorGuard::GlEnableFn glEnableFn, ScissorGuard::GlDisableFn glDisableFn,
                ScissorGuard::GlScissorFn glScissorFn) const noexcept;

    // The label that follows the mouse while a file is dragged (drawn last, over everything).
    void renderDragGhost(QuadBatch& batch, const BrowserState& s, const FontAtlas& font,
                         std::vector<GlyphQuadPx>& glyphScratch, float mouseX, float mouseY,
                         int viewportW, int viewportH, ScissorGuard::GlEnableFn glEnableFn,
                         ScissorGuard::GlDisableFn glDisableFn, ScissorGuard::GlScissorFn glScissorFn) const noexcept;
};

} // namespace aura::ui

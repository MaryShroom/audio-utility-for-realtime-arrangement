#pragma once

#include "ui/Layout2D.hpp"
#include "ui/FontAtlas.hpp"
#include "ui/IconAtlas.hpp"
#include "ui/TextDraw.hpp"

#include <cstdint>
#include <string>
#include <vector>

// The engine types live in the global namespace.
class Mixer;
class MidiPatternStore;
class MidiPattern;
class AudioPool;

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

// A tiny note for the pattern preview: all three numbers are 0..1 inside the preview box
// (y = 1 is the highest pitch).
struct MiniNote {
    float x0{0.0f}, x1{0.0f}, y{0.0f};
};

// One card of the CLIPS tab: a MIDI pattern or an audio file that is in the project.
struct ClipCard {
    bool audio{false};
    std::uint32_t patternId{0};      // patterns only
    std::string name;
    std::string info;                // "2 bars - used x3" / "8 beats"
    std::string path;                // audio only: the key in the AudioPool
    int uses{0};                     // patterns: clip instances that play it (2 or more: linked)
    std::vector<MiniNote> notes;     // patterns: the preview
    std::vector<float> peaks;        // audio: 0..1 per column of the thumbnail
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
    float scrollY{0.0f};         // glides to targetScrollY
    float targetScrollY{0.0f};   // where the wheel wants it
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

    // CLIPS tab. `cards` is rebuilt by BrowserWidget::rebuildCards: patterns first, then audio.
    std::vector<ClipCard> cards;
    std::size_t patternCards{0};
    float sinceCards{1000.0f};           // seconds since the last rebuild
    int cardSelected{-1};
    int pressCard{-1};
    int dragPatternId{-1};               // >= 0 while a pattern card is dragged (an audio card drags like a file)
    bool newPatternReady{false};         // one frame: "+ new pattern" was clicked
    bool dropPatternReady{false};        // one frame: a pattern card was let go at (dropX, dropY)
    int dropPatternId{-1};
    // Renaming a pattern in place (double-click its card, or the Rename button). The box is edited
    // here; Enter / a click elsewhere hands the text to UiMain through renameReady.
    int editCard{-1};
    std::string editText;
    std::size_t editCursor{0}, editAnchor{0};
    bool renameReady{false};
    std::uint32_t renamePatternId{0};
    std::string renameText;
    bool deleteReady{false};             // one frame: the Delete button was clicked
    std::uint32_t deletePatternId{0};
    int selectPatternId{-1};             // select this pattern's card on the next rebuild (a new duplicate)
    bool duplicateReady{false};          // one frame: the Duplicate button was clicked
    std::uint32_t duplicatePatternId{0};
    struct PeakEntry {
        std::string path;
        std::size_t frames{0};
        std::vector<float> peaks;
    };
    std::vector<PeakEntry> peakCache;    // thumbnails, so a long file is scanned once

    // PLUGINS tab: the CLAP effects found on this computer (UiMain fills the list).
    struct PluginRow {
        std::string name;
        std::string vendor;
    };
    std::vector<PluginRow> plugins;
    bool pluginsScanning{false};
    bool rescanReady{false};             // one frame: "Rescan" was clicked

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
    // CLIPS tab layout (content coordinates: y = 0 is the top of the scrolled list).
    static constexpr float kCardPad = 6.0f;
    static constexpr float kHeadH = 18.0f;
    static constexpr float kPatCardH = 46.0f;
    static constexpr float kAudCardH = 40.0f;
    static constexpr float kCardGap = 4.0f;
    static constexpr float kNewBtnH = 22.0f;
    static constexpr float kSectionGap = 10.0f;
    static constexpr float kPreviewW = 56.0f;
    static constexpr float kMinPreviewPanelW = 150.0f;   // narrower than this: no preview
    static constexpr int kPeakColumns = 48;
    static constexpr std::size_t kMaxPreviewNotes = 64;
    static constexpr float kActionBtnH = 20.0f;      // Rename / Duplicate, in the strip under the list
    static constexpr std::size_t kMaxNameBytes = 31;
    static constexpr float kRebuildSec = 0.25f;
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

    // CLIPS tab. Whole bars a pattern covers (at least 1), from its last note end.
    [[nodiscard]] static int patternBars(const MidiPattern& pattern, double beatsPerBar) noexcept;
    // Rebuilds `cards` from the project (UI thread). Call when the tab is shown, about every kRebuildSec.
    static void rebuildCards(BrowserState& s, const MidiPatternStore& patterns, const Mixer& mixer,
                             const AudioPool& pool, double beatsPerBar, double framesPerBeat) noexcept;
    // Cards' content height, and each card / the "+ new pattern" button in content coordinates.
    [[nodiscard]] static float cardsHeight(const BrowserState& s) noexcept;
    [[nodiscard]] static RectPx cardRect(const BrowserState& s, RectPx body, int card) noexcept;   // on screen
    [[nodiscard]] static RectPx newPatternRect(const BrowserState& s, RectPx body) noexcept;       // on screen
    // The three buttons under the CLIPS list: 0 = Rename, 1 = Duplicate, 2 = Delete (they act on the selected pattern).
    [[nodiscard]] static RectPx actionRect(RectPx body, int index) noexcept;
    // True when a pattern card is selected (the buttons work).
    [[nodiscard]] static bool patternSelected(const BrowserState& s) noexcept;
    static void beginEdit(BrowserState& s, int card) noexcept;
    // The card under (x, y), or -1.
    [[nodiscard]] static int cardAt(const BrowserState& s, RectPx body, float x, float y) noexcept;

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

#pragma once

#include "ui/Layout2D.hpp"
#include "ui/FontAtlas.hpp"
#include "ui/TextDraw.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace aura::ui {

class QuadBatch;

// One .aura file the Open box can offer.
struct ProjectFileItem {
    std::string label;   // "folder/name.aura"
    std::string path;    // the full path
};

// The Save As and Open boxes: small windows in the middle of the main window (the app has no native
// file dialog). While one is open it owns the mouse and the keyboard.
struct ProjectDialogState {
    enum class Mode { None, SaveAs, Open };
    Mode mode{Mode::None};

    // Save As: the file name (without .aura) and the folder it goes in.
    std::string dir;
    std::string text;
    std::size_t cursor{0}, anchor{0};
    std::string error;           // shown under the box (a bad name, or "file exists")
    bool overwriteAsk{false};    // the file exists: Enter again overwrites it
    std::string askedName;       // the name that question was about

    // Open: the files found, the chosen one and the first row shown.
    std::vector<ProjectFileItem> items;
    int selected{-1};
    int firstRow{0};
    int lastPressRow{-1};        // the row the last press was on (a double-click needs the same row twice)

    bool dragging{false};        // Save As: the left button went down in the name box and is still held

    // What the box asks for (set for one frame; the caller clears them).
    bool saveReady{false};       // Save pressed: `text` is the name
    bool openReady{false};       // Open pressed: `items[selected].path`
};

class ProjectDialog {
public:
    static constexpr float kW = 420.0f;
    static constexpr float kPad = 12.0f;
    static constexpr float kRowH = 22.0f;
    static constexpr float kListBorder = 1.0f;   // the rows sit inside the list's outline
    static constexpr float kBtnH = 24.0f;
    static constexpr float kBtnW = 80.0f;
    static constexpr int kMaxRows = 10;
    static constexpr std::size_t kMaxNameBytes = 64;

    struct Geo {
        RectPx box{}, title{}, field{}, hint{}, error{}, list{}, ok{}, cancel{};
        int rows{0};   // rows of the list shown at once
    };
    [[nodiscard]] static Geo geo(const ProjectDialogState& s, int viewW, int viewH) noexcept;

    static void openSaveAs(ProjectDialogState& s, std::string dir, std::string suggestedName);
    static void openOpen(ProjectDialogState& s, std::vector<ProjectFileItem> items);
    static void close(ProjectDialogState& s) noexcept;

    // Every .aura file in `dirs` and one level of folders below them, newest first. At most `limit`.
    [[nodiscard]] static std::vector<ProjectFileItem> scan(const std::vector<std::string>& dirs, std::size_t limit = 200);

    // `mouse` is the real mouse (the rest of the program gets none while this is open).
    // `font` turns a click in the name box into a place in the text.
    static void update(ProjectDialogState& s, const MouseInputState& mouse, const FontAtlas& font,
                       int viewW, int viewH) noexcept;

    static void render(QuadBatch& batch, const ProjectDialogState& s, const FontAtlas& font,
                       std::vector<GlyphQuadPx>& glyphScratch, int viewW, int viewH);
};

} // namespace aura::ui

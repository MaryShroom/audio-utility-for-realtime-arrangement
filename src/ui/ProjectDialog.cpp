#include "ui/ProjectDialog.hpp"

#include "ui/PaintKit.hpp"
#include "ui/TextEdit.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <set>

namespace aura::ui {

using namespace paintkit;

namespace {

// Cuts the start off a long string: "...ng/path/name" (a file name matters more than the folder).
std::string fitEnd(const FontAtlas& font, const std::string& text, float maxW) {
    if (font.measureTextWidth(text.c_str()) <= maxW) return text;
    std::string t = text;
    while (t.size() > 4 && font.measureTextWidth(("..." + t).c_str()) > maxW) t.erase(0, 1);
    return "..." + t;
}

// The byte offset (between two characters) nearest to `x` in `text` drawn from `x0`.
std::size_t byteAtX(const FontAtlas& font, const std::string& text, float x0, float x) {
    std::size_t best = 0;
    float bestDist = std::abs(x - x0);
    std::size_t i = 0;
    while (i < text.size()) {
        ++i;
        while (i < text.size() && textedit::isContinuation(text[i])) ++i;
        const float cx = x0 + font.measureTextWidth(text.substr(0, i).c_str());
        const float d = std::abs(x - cx);
        if (d < bestDist) { bestDist = d; best = i; }
    }
    return best;
}

} // namespace

ProjectDialog::Geo ProjectDialog::geo(const ProjectDialogState& s, int viewW, int viewH) noexcept {
    Geo g;
    const float w = std::min(kW, std::max(200.0f, static_cast<float>(viewW) - 40.0f));
    float h = kPad + 20.0f + 8.0f;   // title
    if (s.mode == ProjectDialogState::Mode::SaveAs) {
        h += 24.0f + 6.0f + 16.0f + 6.0f + 16.0f;   // name box, folder, message
    } else {
        g.rows = std::clamp(static_cast<int>(s.items.size()), 3, kMaxRows);
        h += static_cast<float>(g.rows) * kRowH + 2.0f * kListBorder + 6.0f + 16.0f;   // list, the chosen file's folder
    }
    h += 10.0f + kBtnH + kPad;
    g.box = RectPx{std::floor((static_cast<float>(viewW) - w) * 0.5f),
                   std::floor(std::max(20.0f, (static_cast<float>(viewH) - h) * 0.4f)), w, h};
    float y = g.box.y + kPad;
    g.title = RectPx{g.box.x + kPad, y, w - 2.0f * kPad, 20.0f};
    y += 28.0f;
    if (s.mode == ProjectDialogState::Mode::SaveAs) {
        g.field = RectPx{g.box.x + kPad, y, w - 2.0f * kPad, 24.0f};
        y += 30.0f;
        g.hint = RectPx{g.box.x + kPad, y, w - 2.0f * kPad, 16.0f};
        y += 22.0f;
        g.error = RectPx{g.box.x + kPad, y, w - 2.0f * kPad, 16.0f};
        y += 16.0f;
    } else {
        g.list = RectPx{g.box.x + kPad, y, w - 2.0f * kPad, static_cast<float>(g.rows) * kRowH + 2.0f * kListBorder};
        y += g.list.h + 6.0f;
        g.hint = RectPx{g.box.x + kPad, y, w - 2.0f * kPad, 16.0f};
        y += 16.0f;
    }
    y += 10.0f;
    g.cancel = RectPx{g.box.x + w - kPad - kBtnW, y, kBtnW, kBtnH};
    g.ok = RectPx{g.cancel.x - 8.0f - kBtnW, y, kBtnW, kBtnH};
    return g;
}

void ProjectDialog::openSaveAs(ProjectDialogState& s, std::string dir, std::string suggestedName) {
    s = ProjectDialogState{};
    s.mode = ProjectDialogState::Mode::SaveAs;
    s.dir = std::move(dir);
    s.text = std::move(suggestedName);
    s.anchor = 0;                // all selected: typing replaces the name
    s.cursor = s.text.size();
}

void ProjectDialog::openOpen(ProjectDialogState& s, std::vector<ProjectFileItem> items) {
    s = ProjectDialogState{};
    s.mode = ProjectDialogState::Mode::Open;
    s.items = std::move(items);
    s.selected = s.items.empty() ? -1 : 0;
}

void ProjectDialog::close(ProjectDialogState& s) noexcept {
    s.mode = ProjectDialogState::Mode::None;
    s.saveReady = s.openReady = false;
}

std::vector<ProjectFileItem> ProjectDialog::scan(const std::vector<std::string>& dirs, std::size_t limit) {
    namespace fs = std::filesystem;
    struct Found { fs::path path; fs::file_time_type when; };
    std::vector<Found> found;
    std::set<fs::path> seen;
    const auto addFile = [&](const fs::path& p) {
        std::error_code ec;
        if (p.extension() != ".aura" || !fs::is_regular_file(p, ec)) return;
        const fs::path canon = fs::weakly_canonical(p, ec);
        if (ec || !seen.insert(canon).second) return;
        found.push_back(Found{canon, fs::last_write_time(p, ec)});
    };
    const auto scanDir = [&](const fs::path& d) {
        std::error_code ec;
        for (fs::directory_iterator it(d, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
             it.increment(ec)) {
            addFile(it->path());
            if (found.size() >= limit * 4) return;
        }
    };
    for (const std::string& d : dirs) {
        if (d.empty()) continue;
        std::error_code ec;
        const fs::path root(d);
        if (!fs::is_directory(root, ec)) continue;
        scanDir(root);
        std::size_t folders = 0;
        for (fs::directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end && folders < 200; it.increment(ec)) {
            const std::string name = it->path().filename().string();
            if (name.empty() || name[0] == '.' || !it->is_directory(ec)) continue;
            ++folders;
            scanDir(it->path());
        }
    }
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.when > b.when; });
    if (found.size() > limit) found.resize(limit);
    std::vector<ProjectFileItem> out;
    out.reserve(found.size());
    for (const Found& f : found) {
        out.push_back(ProjectFileItem{f.path.parent_path().filename().string() + "/" + f.path.filename().string(), f.path.string()});
    }
    return out;
}

void ProjectDialog::update(ProjectDialogState& s, const MouseInputState& m, const FontAtlas& font,
                           int viewW, int viewH) noexcept {
    if (s.mode == ProjectDialogState::Mode::None) return;
    const Geo g = geo(s, viewW, viewH);
    const auto at = [&](RectPx r) { return pointInRect(r, m.x, m.y); };
    const bool saveAs = s.mode == ProjectDialogState::Mode::SaveAs;

    if (m.deselectPressed) {   // Esc
        close(s);
        return;
    }
    if (m.leftPressed && at(g.cancel)) {
        close(s);
        return;
    }
    if (saveAs) {
        namespace te = textedit;
        const std::string before = s.text;
        const bool extend = m.shiftHeld;
        s.cursor = std::min(s.cursor, s.text.size());
        s.anchor = std::min(s.anchor, s.text.size());
        // Mouse: a press puts the cursor there, dragging selects, a double-click selects all.
        const float textX0 = g.field.x + 6.0f;
        if (m.leftPressed && at(g.field)) {
            s.cursor = byteAtX(font, s.text, textX0, m.x);
            if (m.leftDoubleClicked) te::selectAll(s.text, s.cursor, s.anchor);
            else if (!extend) s.anchor = s.cursor;
            s.dragging = !m.leftDoubleClicked;
        } else if (s.dragging && m.leftDown) {
            s.cursor = byteAtX(font, s.text, textX0, m.x);
        }
        if (!m.leftDown) s.dragging = false;
        if (m.selectAllPressed) te::selectAll(s.text, s.cursor, s.anchor);
        if (m.text[0] != '\0') te::insert(s.text, s.cursor, s.anchor, m.text, kMaxNameBytes);
        if (m.backspaceKey) te::backspace(s.text, s.cursor, s.anchor);
        if (m.deleteKey) te::del(s.text, s.cursor, s.anchor);
        if (m.leftKey) te::moveLeft(s.text, s.cursor, s.anchor, extend);
        if (m.rightKey) te::moveRight(s.text, s.cursor, s.anchor, extend);
        if (m.homeKey) te::moveHome(s.cursor, s.anchor, extend);
        if (m.endKey) te::moveEnd(s.text, s.cursor, s.anchor, extend);
        if (s.text != before) {   // a new name: the old question and message do not apply
            s.overwriteAsk = false;
            s.error.clear();
        }
        if (m.enterKey || (m.leftPressed && at(g.ok))) s.saveReady = true;
        return;
    }

    // Open: choose a row, then Open (or double-click, or Enter).
    const int n = static_cast<int>(s.items.size());
    if (n > 0) {
        const int selectedBefore = s.selected;
        if (m.menuDown) s.selected = std::min(n - 1, s.selected + 1);
        if (m.menuUp) s.selected = std::max(0, s.selected - 1);
        if (m.wheelY != 0.0f && at(g.box)) s.firstRow -= static_cast<int>(std::lround(m.wheelY * 3.0f));
        if (m.leftPressed && at(g.list)) {
            const int row = s.firstRow + static_cast<int>(std::floor((m.y - g.list.y - kListBorder) / kRowH));
            if (row >= 0 && row < n) {
                s.selected = row;
                // SDL counts two quick clicks as a double-click even on different rows: ask for the same row.
                if (m.leftDoubleClicked && row == s.lastPressRow) s.openReady = true;
                s.lastPressRow = row;
            } else {
                s.lastPressRow = -1;
            }
        } else if (m.leftPressed) {
            s.lastPressRow = -1;
        }
        // Keep the chosen row in view; keep the list inside its range.
        if (s.selected >= 0 && s.selected != selectedBefore) {   // not after a wheel scroll: it may leave the row off screen
            if (s.selected < s.firstRow) s.firstRow = s.selected;
            if (s.selected >= s.firstRow + g.rows) s.firstRow = s.selected - g.rows + 1;
        }
        s.firstRow = std::clamp(s.firstRow, 0, std::max(0, n - g.rows));
    }
    if (s.selected >= 0 && (m.enterKey || (m.leftPressed && at(g.ok)))) s.openReady = true;
}

void ProjectDialog::render(QuadBatch& batch, const ProjectDialogState& s, const FontAtlas& font,
                           std::vector<GlyphQuadPx>& glyphScratch, int viewW, int viewH) {
    if (s.mode == ProjectDialogState::Mode::None || viewW <= 0 || viewH <= 0) return;
    const Painter paint{batch, viewW, viewH};
    const TextPainter words{paint, font, glyphScratch};
    const Geo g = geo(s, viewW, viewH);
    const RectPx all{0.0f, 0.0f, static_cast<float>(viewW), static_cast<float>(viewH)};
    const float lineH = font.ascent() - font.descent();
    const bool saveAs = s.mode == ProjectDialogState::Mode::SaveAs;

    // A shadow offset to the lower right, then the box.
    paint.fill(RectPx{g.box.x + 4.0f, g.box.y + 4.0f, g.box.w, g.box.h}, all, theme::kGrid);
    paint.fill(g.box, all, theme::kPaper);
    paint.outline(g.box, all, theme::kInk);
    paint.outline(RectPx{g.box.x + 1.0f, g.box.y + 1.0f, g.box.w - 2.0f, g.box.h - 2.0f}, all, theme::kInk);

    words.text(saveAs ? "SAVE AS" : "OPEN PROJECT", g.title.x, g.title.y, g.box, theme::kInk);
    paint.hLine(g.title.x, g.title.y + 18.0f, g.title.w, g.box, theme::kInk);

    const auto button = [&](RectPx r, const char* text, bool enabled) {
        paint.outline(r, g.box, enabled ? theme::kInk : theme::kSoft);
        words.centred(text, r, g.box, enabled ? theme::kInk : theme::kSoft);
    };

    if (saveAs) {
        paint.outline(g.field, g.box, theme::kInk);
        const RectPx inner{g.field.x + 1.0f, g.field.y, g.field.w - 2.0f, g.field.h};
        const float x0 = g.field.x + 6.0f;
        const float ty = g.field.y + (g.field.h - lineH) * 0.5f;
        const std::size_t lo = std::min(std::min(s.cursor, s.anchor), s.text.size());
        const std::size_t hi = std::min(std::max(s.cursor, s.anchor), s.text.size());
        const float a = font.measureTextWidth(s.text.substr(0, lo).c_str());
        const float c = font.measureTextWidth(s.text.substr(0, hi).c_str());
        if (hi > lo) paint.fill(RectPx{x0 + a, g.field.y + 3.0f, c - a, g.field.h - 6.0f}, inner, theme::kGrid);
        words.text(s.text.c_str(), x0, ty, inner, theme::kInk);
        const float cx = x0 + font.measureTextWidth(s.text.substr(0, std::min(s.cursor, s.text.size())).c_str());
        paint.vLine(std::floor(cx), g.field.y + 3.0f, g.field.h - 6.0f, inner, theme::kInk);
        // ".aura" is added by the program: shown at the right edge of the box
        const float extW = font.measureTextWidth(".aura");
        words.text(".aura", g.field.x + g.field.w - extW - 6.0f, ty, inner, theme::kSoft);
        const std::string where = fitEnd(font, "In " + s.dir, g.hint.w);
        words.text(where.c_str(), g.hint.x, g.hint.y, g.hint, theme::kSoft);
        if (!s.error.empty()) words.text(s.error.c_str(), g.error.x, g.error.y, g.error, theme::kInk);
        button(g.ok, "Save", true);
    } else {
        paint.outline(g.list, g.box, theme::kInk);
        const int n = static_cast<int>(s.items.size());
        if (n == 0) {
            words.text("No .aura files found here.", g.list.x + 6.0f, g.list.y + 6.0f, g.list, theme::kSoft);
        }
        for (int i = 0; i < g.rows; ++i) {
            const int idx = s.firstRow + i;
            if (idx < 0 || idx >= n) break;
            const RectPx row{g.list.x + 1.0f, g.list.y + kListBorder + static_cast<float>(i) * kRowH, g.list.w - 2.0f, kRowH};
            if (idx == s.selected) paint.fill(row, g.list, theme::kGrid);
            const std::string label = fitEnd(font, s.items[static_cast<std::size_t>(idx)].label, row.w - 12.0f);
            words.text(label.c_str(), row.x + 6.0f, row.y + (row.h - lineH) * 0.5f, row, theme::kInk);
        }
        if (n > g.rows) {   // a thin scroll bar
            const float len = std::max(12.0f, g.list.h * static_cast<float>(g.rows) / static_cast<float>(n));
            const float top = g.list.y + (g.list.h - len) * static_cast<float>(s.firstRow) / static_cast<float>(n - g.rows);
            paint.fill(RectPx{g.list.x + g.list.w - 5.0f, top, 4.0f, len}, g.list, theme::kSoft);
        }
        if (s.selected >= 0 && s.selected < n) {
            const std::string full = fitEnd(font, s.items[static_cast<std::size_t>(s.selected)].path, g.hint.w);
            words.text(full.c_str(), g.hint.x, g.hint.y, g.hint, theme::kSoft);
        }
        button(g.ok, "Open", s.selected >= 0);
    }
    button(g.cancel, "Cancel", true);
}

} // namespace aura::ui

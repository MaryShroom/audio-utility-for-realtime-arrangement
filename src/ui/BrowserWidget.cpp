#include "ui/BrowserWidget.hpp"

#include "ui/PaintKit.hpp"
#include "ui/TextWrap.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace aura::ui {

namespace fs = std::filesystem;
using namespace paintkit;

namespace {

// Text broken into lines that fit `maxW`, drawn from the top of `area`; centred in it if `centre`.
void drawWrapped(const TextPainter& words, const FontAtlas& font, const std::string& text, RectPx area,
                 const RectPx& clip, ColorRgb colour, bool centre, std::size_t maxLines) {
    const float lineH = font.ascent() - font.descent();
    const float pad = 6.0f;
    const auto measure = [&](const std::string& t) { return font.measureTextWidth(t.c_str()); };
    const std::vector<std::string> lines = wrapText(text, area.w - 2.0f * pad, maxLines, measure);
    const float total = lineH * static_cast<float>(lines.size());
    float y = centre ? std::floor(area.y + (area.h - total) * 0.5f) : area.y;
    for (const std::string& l : lines) {
        const float w = font.measureTextWidth(l.c_str());
        const float x = centre ? std::floor(area.x + (area.w - w) * 0.5f) : area.x + pad;
        words.text(l.c_str(), x, y, clip, colour);
        y += lineH;
    }
}

bool isWav(const fs::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
    return ext == ".wav";
}

bool isProject(const fs::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
    return ext == ".aura";
}

bool lessNoCase(const std::string& a, const std::string& b) {
    const std::size_t n = std::min(a.size(), b.size());
    for (std::size_t i = 0; i < n; ++i) {
        const int ca = std::tolower(static_cast<unsigned char>(a[i]));
        const int cb = std::tolower(static_cast<unsigned char>(b[i]));
        if (ca != cb) return ca < cb;
    }
    return a.size() < b.size();
}

bool isOpen(const BrowserState& s, const std::string& path) {
    return std::find(s.expanded.begin(), s.expanded.end(), path) != s.expanded.end();
}

// Adds the entries of `dir` (and of its open folders) to `out`. Never throws: an unreadable folder is just empty.
void scanDir(const BrowserState& s, const fs::path& dir, int depth, std::vector<BrowserRow>& out) {
    std::error_code ec;
    std::vector<BrowserRow> dirs, files;
    for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (name.empty() || name[0] == '.') continue;   // hidden files and folders stay hidden
        std::error_code e2;
        if (it->is_directory(e2) && !e2) {
            dirs.push_back(BrowserRow{name, it->path().string(), true, depth, 0});
        } else if (it->is_regular_file(e2) && !e2 && (isWav(it->path()) || isProject(it->path()))) {
            const std::uintmax_t sz = it->file_size(e2);
            files.push_back(BrowserRow{name, it->path().string(), false, depth, e2 ? 0 : sz});
        }
        if (dirs.size() + files.size() > BrowserWidget::kMaxRows) break;
    }
    const auto byName = [](const BrowserRow& a, const BrowserRow& b) { return lessNoCase(a.name, b.name); };
    std::sort(dirs.begin(), dirs.end(), byName);
    std::sort(files.begin(), files.end(), byName);
    for (BrowserRow& d : dirs) {
        const bool open = isOpen(s, d.path);
        const std::string path = d.path;
        out.push_back(std::move(d));
        if (open && out.size() < BrowserWidget::kMaxRows && depth < 16) scanDir(s, path, depth + 1, out);
    }
    for (BrowserRow& f : files) {
        if (out.size() >= BrowserWidget::kMaxRows) return;
        out.push_back(std::move(f));
    }
}

} // namespace

void BrowserWidget::rescan(BrowserState& s) noexcept {
    try {
        std::string keep;
        if (s.selected >= 0 && s.selected < static_cast<int>(s.rows.size())) keep = s.rows[static_cast<std::size_t>(s.selected)].path;
        std::vector<BrowserRow> rows;
        if (!s.root.empty()) scanDir(s, fs::path(s.root), 0, rows);
        s.rows = std::move(rows);
        s.selected = -1;
        if (!keep.empty()) {
            for (std::size_t i = 0; i < s.rows.size(); ++i) {
                if (s.rows[i].path == keep) s.selected = static_cast<int>(i);
            }
        }
        // A press or drag in progress points at a row index: drop it when the rows changed under it.
        if (s.pressRow >= static_cast<int>(s.rows.size())) s.pressRow = -1;
    } catch (...) {
        s.rows.clear();
        s.selected = -1;
        s.pressRow = -1;
    }
    s.sinceScan = 0.0f;
}

std::string BrowserWidget::sizeText(std::uintmax_t bytes) {
    char buf[32];
    if (bytes >= (1ull << 20)) std::snprintf(buf, sizeof buf, "%.1f MB", static_cast<double>(bytes) / (1 << 20));
    else if (bytes >= (1ull << 10)) std::snprintf(buf, sizeof buf, "%.0f KB", static_cast<double>(bytes) / (1 << 10));
    else std::snprintf(buf, sizeof buf, "%u B", static_cast<unsigned>(bytes));
    return buf;
}

RectPx BrowserWidget::tabRect(RectPx body, int tab) noexcept {
    const float w = body.w / static_cast<float>(BrowserState::kTabCount);
    return RectPx{std::floor(body.x + w * static_cast<float>(tab)), body.y,
                  std::floor(body.x + w * static_cast<float>(tab + 1)) - std::floor(body.x + w * static_cast<float>(tab)), kTabH};
}

RectPx BrowserWidget::listRect(RectPx body) noexcept {
    const float top = kTabH + 1.0f;
    return RectPx{body.x, body.y + top, body.w, std::max(0.0f, body.h - top - kStatusH)};
}

float BrowserWidget::maxScroll(const BrowserState& s, RectPx body) noexcept {
    return std::max(0.0f, static_cast<float>(s.rows.size()) * kRowH - listRect(body).h);
}

void BrowserWidget::update(BrowserState& s, const MouseInputState& mouse, const MouseInputState& rawMouse,
                           float dtSec, RectPx body) noexcept {
    if (s.statusSec > 0.0f) {
        s.statusSec -= dtSec;
        if (s.statusSec <= 0.0f) s.status.clear();
    }

    const bool visible = body.w > 8.0f && body.h > kTabH + kRowH;
    if (!visible) {   // hidden (folded, or too small): let go of anything in progress
        s.pressRow = -1;
        s.dragging = false;
        return;
    }

    // A drag in progress is followed with the raw mouse, even outside the panel.
    if (s.dragging || s.pressRow >= 0) {
        if (!rawMouse.leftDown) {   // let go
            if (s.dragging) {
                s.dropReady = true;
                s.dropPath = s.dragPath;
                s.dropX = rawMouse.x;
                s.dropY = rawMouse.y;
            }
            s.dragging = false;
            s.pressRow = -1;
            return;
        }
        if (!s.dragging && s.pressRow >= 0 && s.pressRow < static_cast<int>(s.rows.size())) {
            const float dx = rawMouse.x - s.pressX, dy = rawMouse.y - s.pressY;
            if (dx * dx + dy * dy >= kDragStartPx * kDragStartPx) {
                const BrowserRow& r = s.rows[static_cast<std::size_t>(s.pressRow)];
                s.dragging = true;
                s.dragPath = r.path;
                s.dragName = r.name;
            }
        }
        if (s.dragging) return;   // nothing else reacts while a file is in the air
    }

    if (s.tab == BrowserState::Tab::Files) {
        s.sinceScan += dtSec;
        if (s.sinceScan >= kRescanSec) rescan(s);
    }

    if (mouse.leftPressed) {
        for (int t = 0; t < BrowserState::kTabCount; ++t) {
            if (pointInRect(tabRect(body, t), mouse.x, mouse.y)) {
                s.tab = static_cast<BrowserState::Tab>(t);
                s.pressRow = -1;
                if (s.tab == BrowserState::Tab::Files) rescan(s);
            }
        }
    }
    if (s.tab != BrowserState::Tab::Files) return;

    const RectPx list = listRect(body);
    s.scrollY = std::clamp(s.scrollY, 0.0f, maxScroll(s, body));
    if (pointInRect(list, mouse.x, mouse.y)) {
        if (mouse.wheelY != 0.0f && !mouse.ctrlHeld) {
            s.scrollY = std::clamp(s.scrollY - mouse.wheelY * kRowH * 3.0f, 0.0f, maxScroll(s, body));
        }
        if (mouse.leftPressed) {
            const float rel = mouse.y - list.y + s.scrollY;
            const int row = static_cast<int>(std::floor(rel / kRowH));
            if (row >= 0 && row < static_cast<int>(s.rows.size())) {
                const BrowserRow& r = s.rows[static_cast<std::size_t>(row)];
                const bool wasSelected = (s.selected == row);
                s.selected = row;
                if (!r.isDir && isProject(r.path)) {
                    // A project file: double-click opens it (the second click must be on the same row).
                    if (wasSelected && mouse.leftDoubleClicked) {
                        s.openReady = true;
                        s.openPath = r.path;
                    }
                } else if (r.isDir) {
                    const auto it = std::find(s.expanded.begin(), s.expanded.end(), r.path);
                    if (it == s.expanded.end()) s.expanded.push_back(r.path);
                    else s.expanded.erase(it);
                    rescan(s);
                } else {
                    s.pressRow = row;
                    s.pressX = mouse.x;
                    s.pressY = mouse.y;
                }
            }
        }
    }
}

void BrowserWidget::render(QuadBatch& batch, const BrowserState& s, const FontAtlas& font, const IconAtlas& icons,
                           std::vector<GlyphQuadPx>& glyphScratch, RectPx body, int viewportW, int viewportH,
                           ScissorGuard::GlEnableFn glEnableFn, ScissorGuard::GlDisableFn glDisableFn,
                           ScissorGuard::GlScissorFn glScissorFn) const noexcept {
    if (viewportW <= 0 || viewportH <= 0 || body.w <= 8.0f || body.h <= kTabH) return;

    drawClippedRegion(batch, body, viewportW, viewportH, glEnableFn, glDisableFn, glScissorFn,
        [&](QuadBatch& b) noexcept {
            const Painter paint{b, viewportW, viewportH};
            const TextPainter words{paint, font, glyphScratch};
            const float lineH = font.ascent() - font.descent();
            static const char* const kTabNames[BrowserState::kTabCount] = {"FILES", "CLIPS", "PLUGINS"};

            paint.fill(body, body, theme::kPaper);
            for (int t = 0; t < BrowserState::kTabCount; ++t) {
                const RectPx r = tabRect(body, t);
                const bool on = (static_cast<int>(s.tab) == t);
                if (on) paint.fill(r, body, theme::kInk);
                paint.outline(r, body, theme::kInk);
                words.centred(kTabNames[t], r, body, on ? theme::kPaper : theme::kInk);
            }

            if (s.tab != BrowserState::Tab::Files) {
                drawWrapped(words, font, s.tab == BrowserState::Tab::Clips ? "MIDI patterns will be listed here." : "Plugins will be listed here.",
                            RectPx{body.x, body.y + kTabH, body.w, std::max(0.0f, body.h - kTabH)}, body, theme::kSoft, true, 6);
                return;
            }

            const RectPx list = listRect(body);
            if (s.rows.empty()) {
                drawWrapped(words, font, s.root.empty() ? "No folder." : "No .wav or .aura files here.", list, body, theme::kSoft, true, 4);
            }
            const float first = std::floor(s.scrollY / kRowH);
            for (int i = std::max(0, static_cast<int>(first)); i < static_cast<int>(s.rows.size()); ++i) {
                const float y = list.y + static_cast<float>(i) * kRowH - s.scrollY;
                if (y >= list.y + list.h) break;
                const BrowserRow& r = s.rows[static_cast<std::size_t>(i)];
                const RectPx rr{list.x, y, list.w, kRowH};
                if (i == s.selected) paint.fill(rr, list, theme::kGrid);
                const float x = list.x + 6.0f + static_cast<float>(r.depth) * kIndentPx;
                const float ty = y + (kRowH - lineH) * 0.5f;
                // [triangle][icon] name. Files have no triangle but keep its space, so names line up.
                const RectPx triSlot{x, y, kTriSlotW, kRowH};
                const RectPx typeSlot{x + kTriSlotW, y, kTypeSlotW, kRowH};
                const float nameX = x + kTriSlotW + kTypeSlotW + 3.0f;
                if (r.isDir) {
                    const bool open = isOpen(s, r.path);
                    icons.drawInSlot(b, open ? IconId::TriDown : IconId::TriRight, triSlot, list, viewportW, viewportH, theme::kInk);
                    icons.drawInSlot(b, open ? IconId::FolderOpen : IconId::Folder, typeSlot, list, viewportW, viewportH, theme::kInk);
                    words.text((r.name + "/").c_str(), nameX, ty, list, theme::kInk);
                } else {
                    icons.drawInSlot(b, isProject(r.path) ? IconId::Aura : IconId::Wav, typeSlot, list, viewportW, viewportH, theme::kInk);
                    const std::string size = sizeText(r.bytes);
                    const float sw = font.measureTextWidth(size.c_str());
                    const bool showSize = list.w > 190.0f;
                    // The name is cut off at the size column, not drawn over it.
                    const RectPx nameClip{list.x, list.y, std::max(0.0f, (showSize ? list.x + list.w - sw - 14.0f : list.x + list.w) - list.x), list.h};
                    words.text(r.name.c_str(), nameX, ty, nameClip, theme::kInk);
                    if (showSize) words.text(size.c_str(), list.x + list.w - sw - 8.0f, ty, list, theme::kSoft);
                }
            }
            // Scroll bar (wheel only: no dragging yet)
            const float maxS = maxScroll(s, body);
            if (maxS > 0.0f) {
                const float total = static_cast<float>(s.rows.size()) * kRowH;
                const float len = std::max(14.0f, list.h * list.h / total);
                const float top = list.y + (list.h - len) * (s.scrollY / maxS);
                paint.fill(RectPx{list.x + list.w - kScrollbarW, top, kScrollbarW - 1.0f, len}, list, theme::kSoft);
            }
            // Status line (and the folder name when nothing is being said)
            const RectPx st{body.x, body.y + body.h - kStatusH, body.w, kStatusH};
            paint.hLine(st.x, st.y, st.w, body, theme::kGrid);
            std::string line = s.status;
            if (line.empty()) {
                const std::size_t cut = s.root.find_last_of("/\\");
                line = s.root.empty() ? "" : (cut == std::string::npos ? s.root : s.root.substr(cut + 1)) + "/  -  drag a .wav onto a track, double-click a .aura to open";
            }
            // Up to two lines; a longer message ends in "..". (The single line is centred in the strip.)
            const float lineH2 = lineH * 2.0f;
            drawWrapped(words, font, line, RectPx{st.x, st.y + std::max(0.0f, (kStatusH - lineH2) * 0.5f), st.w, lineH2},
                        body, s.status.empty() ? theme::kSoft : theme::kInk, false, 2);
        });
}

void BrowserWidget::renderDragGhost(QuadBatch& batch, const BrowserState& s, const FontAtlas& font,
                                    std::vector<GlyphQuadPx>& glyphScratch, float mouseX, float mouseY,
                                    int viewportW, int viewportH, ScissorGuard::GlEnableFn glEnableFn,
                                    ScissorGuard::GlDisableFn glDisableFn, ScissorGuard::GlScissorFn glScissorFn) const noexcept {
    if (!s.dragging || viewportW <= 0 || viewportH <= 0) return;
    const float tw = font.measureTextWidth(s.dragName.c_str());
    const float lineH = font.ascent() - font.descent();
    RectPx r{mouseX + 12.0f, mouseY + 10.0f, tw + 12.0f, lineH + 6.0f};
    r.x = std::clamp(r.x, 0.0f, std::max(0.0f, static_cast<float>(viewportW) - r.w));
    r.y = std::clamp(r.y, 0.0f, std::max(0.0f, static_cast<float>(viewportH) - r.h));
    drawClippedRegion(batch, r, viewportW, viewportH, glEnableFn, glDisableFn, glScissorFn,
        [&](QuadBatch& b) noexcept {
            const Painter paint{b, viewportW, viewportH};
            const TextPainter words{paint, font, glyphScratch};
            paint.fill(r, r, theme::kPaper);
            paint.outline(r, r, theme::kInk);
            words.centred(s.dragName.c_str(), r, r, theme::kInk);
        });
}

} // namespace aura::ui

#include "ui/BrowserWidget.hpp"

#include "MidiTrack.hpp"
#include "Mixer.hpp"
#include "ProjectIO.hpp"

#include "ui/PaintKit.hpp"
#include "ui/SmoothScroll.hpp"
#include "ui/TextEdit.hpp"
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


// The thumbnail of a file: the loudest sample in each of `columns` equal slices (0..1).
std::vector<float> computePeaks(const AudioClipData& d, int columns) {
    std::vector<float> out(static_cast<std::size_t>(columns), 0.0f);
    const std::size_t frames = d.frameCount();
    if (frames == 0 || d.channels() == 0 || columns <= 0) return out;
    for (int c = 0; c < columns; ++c) {
        const std::size_t a = frames * static_cast<std::size_t>(c) / static_cast<std::size_t>(columns);
        const std::size_t b = std::max(a + 1, frames * static_cast<std::size_t>(c + 1) / static_cast<std::size_t>(columns));
        float m = 0.0f;
        for (std::size_t f = a; f < b && f < frames; ++f) {
            for (unsigned ch = 0; ch < d.channels(); ++ch) m = std::max(m, std::fabs(d.sampleAt(f, ch)));
        }
        out[static_cast<std::size_t>(c)] = std::min(1.0f, m);
    }
    return out;
}

// A dashed rectangle outline (the "+ new pattern" button).
void dashedOutline(const Painter& paint, RectPx r, const RectPx& clip, ColorRgb c) {
    constexpr float kDash = 3.0f, kStep = 6.0f;
    for (float x = 0.0f; x < r.w; x += kStep) {
        const float w = std::min(kDash, r.w - x);
        paint.hLine(r.x + x, r.y, w, clip, c);
        paint.hLine(r.x + x, r.y + r.h - 1.0f, w, clip, c);
    }
    for (float y = 0.0f; y < r.h; y += kStep) {
        const float h = std::min(kDash, r.h - y);
        paint.vLine(r.x, r.y + y, h, clip, c);
        paint.vLine(r.x + r.w - 1.0f, r.y + y, h, clip, c);
    }
}

// Section header: "PATTERNS (MIDI)" with a thin line under it.
void sectionHead(const Painter& paint, const TextPainter& words, const FontAtlas& font, const char* text,
                 float x, float y, float w, const RectPx& clip) {
    const float lineH = font.ascent() - font.descent();
    words.text(text, x, y + (BrowserWidget::kHeadH - lineH) * 0.5f - 1.0f, clip, theme::kSoft);
    paint.hLine(x, y + BrowserWidget::kHeadH - 2.0f, w, clip, theme::kGrid);
}

} // namespace

void BrowserWidget::rescan(BrowserState& s) noexcept {
    try {
        std::string keep;
        if (s.selected >= 0 && s.selected < static_cast<int>(s.rows.size()))
            keep = s.rows[static_cast<std::size_t>(s.selected)].path;
            
        std::string pressed;
        if (s.pressRow >= 0 && s.pressRow < static_cast<int>(s.rows.size()))
            pressed = s.rows[static_cast<std::size_t>(s.pressRow)].path;
            
        std::vector<BrowserRow> rows;
        if (!s.root.empty()) scanDir(s, fs::path(s.root), 0, rows);
        s.rows = std::move(rows);
        s.selected = -1;
        if (!keep.empty()) {
            for (std::size_t i = 0; i < s.rows.size(); ++i) {
                if (s.rows[i].path == keep) s.selected = static_cast<int>(i);
            }
        }
        // A press in progress follows its file by path to the new row index; it is dropped if the file is gone.
        s.pressRow = -1;
        for (std::size_t i = 0; i < s.rows.size(); ++i) {
            if (!pressed.empty() && s.rows[i].path == pressed) s.pressRow = static_cast<int>(i);
        }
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
    if (s.tab == BrowserState::Tab::Plugins) {   // (the Rescan button above the list does not scroll)
        return std::max(0.0f, static_cast<float>(s.plugins.size()) * kRowH - (listRect(body).h - kRowH));
    }
    const float content = s.tab == BrowserState::Tab::Clips ? cardsHeight(s) : static_cast<float>(s.rows.size()) * kRowH;
    return std::max(0.0f, content - listRect(body).h);
}

int BrowserWidget::patternBars(const MidiPattern& pattern, double beatsPerBar) noexcept {
    const double bar = std::max(1.0, beatsPerBar);
    double end = 0.0;
    for (const MidiNote& n : pattern.notes()) end = std::max(end, n.startBeat + n.durationBeats);
    return std::max(1, static_cast<int>(std::ceil(end / bar - 1e-9)));
}

void BrowserWidget::rebuildCards(BrowserState& s, const MidiPatternStore& patterns, const Mixer& mixer,
                                 const AudioPool& pool, double beatsPerBar, double framesPerBeat) noexcept {
    try {
        s.sinceCards = 0.0f;
        // The selection is remembered by what it is, not by its position: cards come and go.
        // editCard and pressCard stay plain indices.
        int keepPattern = s.selectPatternId;
        std::string keepPath;
        if (keepPattern < 0 && s.cardSelected >= 0 && static_cast<std::size_t>(s.cardSelected) < s.cards.size()) {
            const ClipCard& old = s.cards[static_cast<std::size_t>(s.cardSelected)];
            if (old.audio) keepPath = old.path;
            else keepPattern = static_cast<int>(old.patternId);
        }
        s.selectPatternId = -1;
        std::vector<ClipCard> cards;
        const std::size_t np = patterns.count();
        cards.reserve(np + pool.size());

        std::vector<int> used(np, 0);   // how many clip instances use each pattern
        for (std::size_t t = 0; t < mixer.trackCount(); ++t) {
            const MixerTrack& mt = mixer.trackAt(t);
            if (mt.isRemoved() || !mt.isMidi()) continue;
            for (const MidiClipInstance& ci : mt.midi->instances()) {
                if (ci.patternId < np) ++used[ci.patternId];
            }
        }

        for (std::size_t id = 0; id < np; ++id) {
            const auto pid = static_cast<std::uint32_t>(id);
            if (patterns.isRemoved(pid)) continue;
            ClipCard c;
            c.patternId = pid;
            c.uses = used[id];
            c.name = patterns.name(pid);
            const MidiPattern& pat = patterns.pattern(pid);
            const int bars = patternBars(pat, beatsPerBar);
            c.info = std::to_string(bars) + (bars == 1 ? " bar" : " bars") + " - used x" + std::to_string(used[id]);

            const std::vector<MidiNote>& notes = pat.notes();
            if (!notes.empty()) {
                const double len = static_cast<double>(bars) * std::max(1.0, beatsPerBar);
                int lo = 127, hi = 0;
                for (const MidiNote& n : notes) {
                    lo = std::min<int>(lo, n.pitch);
                    hi = std::max<int>(hi, n.pitch);
                }
                const std::size_t take = std::min(notes.size(), kMaxPreviewNotes);   // a huge pattern: every n-th note
                for (std::size_t i = 0; i < take; ++i) {
                    const MidiNote& n = notes[i * notes.size() / take];
                    MiniNote m;
                    m.x0 = static_cast<float>(std::clamp(n.startBeat / len, 0.0, 1.0));
                    m.x1 = static_cast<float>(std::clamp((n.startBeat + n.durationBeats) / len, 0.0, 1.0));
                    m.y = hi > lo ? static_cast<float>(n.pitch - lo) / static_cast<float>(hi - lo) : 0.5f;
                    c.notes.push_back(m);
                }
            }
            cards.push_back(std::move(c));
        }
        s.patternCards = cards.size();

        for (const auto& e : pool.entries()) {
            if (e.second == nullptr) continue;
            ClipCard c;
            c.audio = true;
            c.path = e.first;
            c.name = e.second->name().empty() ? std::filesystem::path(e.first).filename().string() : e.second->name();
            const double beats = framesPerBeat > 0.0 ? static_cast<double>(e.second->frameCount()) / framesPerBeat : 0.0;
            char buf[48];
            std::snprintf(buf, sizeof buf, beats < 10.0 ? "%.1f beats" : "%.0f beats", beats);
            c.info = buf;
            // Thumbnail: scanned once per file.
            auto it = std::find_if(s.peakCache.begin(), s.peakCache.end(), [&](const BrowserState::PeakEntry& p) {
                return p.path == e.first && p.frames == e.second->frameCount();
            });
            if (it == s.peakCache.end()) {
                s.peakCache.push_back(BrowserState::PeakEntry{e.first, e.second->frameCount(), computePeaks(*e.second, kPeakColumns)});
                it = s.peakCache.end() - 1;
            }
            c.peaks = it->peaks;
            cards.push_back(std::move(c));
        }
        s.cards = std::move(cards);
        s.cardSelected = -1;
        for (std::size_t i = 0; i < s.cards.size(); ++i) {
            const ClipCard& c = s.cards[i];
            if (c.audio ? (!keepPath.empty() && c.path == keepPath) : (keepPattern >= 0 && c.patternId == static_cast<std::uint32_t>(keepPattern))) {
                s.cardSelected = static_cast<int>(i);
                break;
            }
        }
        if (s.editCard >= static_cast<int>(s.patternCards)) s.editCard = -1;
        if (s.pressCard >= static_cast<int>(s.cards.size())) s.pressCard = -1;
    } catch (...) {
        s.cards.clear();
        s.patternCards = 0;
        s.cardSelected = -1;
        s.pressCard = -1;
    }
}

// Content-coordinate top of a card: patterns, the "+ new pattern" button, then the audio section.
namespace {
float patternsTop() { return BrowserWidget::kHeadH; }
float newBtnTop(const BrowserState& s) {
    return patternsTop() + static_cast<float>(s.patternCards) * (BrowserWidget::kPatCardH + BrowserWidget::kCardGap);
}
float audioHeadTop(const BrowserState& s) { return newBtnTop(s) + BrowserWidget::kNewBtnH + BrowserWidget::kSectionGap; }
float cardTop(const BrowserState& s, int card) {
    const auto i = static_cast<std::size_t>(card);
    if (i < s.patternCards) return patternsTop() + static_cast<float>(i) * (BrowserWidget::kPatCardH + BrowserWidget::kCardGap);
    return audioHeadTop(s) + BrowserWidget::kHeadH +
           static_cast<float>(i - s.patternCards) * (BrowserWidget::kAudCardH + BrowserWidget::kCardGap);
}
float cardHeight(const BrowserState& s, int card) {
    return static_cast<std::size_t>(card) < s.patternCards ? BrowserWidget::kPatCardH : BrowserWidget::kAudCardH;
}
} // namespace

float BrowserWidget::cardsHeight(const BrowserState& s) noexcept {
    const std::size_t na = s.cards.size() - std::min(s.cards.size(), s.patternCards);
    return audioHeadTop(s) + kHeadH + static_cast<float>(na) * (kAudCardH + kCardGap) + kCardPad;
}

RectPx BrowserWidget::cardRect(const BrowserState& s, RectPx body, int card) noexcept {
    const RectPx list = listRect(body);
    return RectPx{list.x + kCardPad, list.y + cardTop(s, card) - s.scrollY, list.w - 2.0f * kCardPad - kScrollbarW,
                  cardHeight(s, card)};
}

RectPx BrowserWidget::newPatternRect(const BrowserState& s, RectPx body) noexcept {
    const RectPx list = listRect(body);
    return RectPx{list.x + kCardPad, list.y + newBtnTop(s) - s.scrollY, list.w - 2.0f * kCardPad - kScrollbarW, kNewBtnH};
}

RectPx BrowserWidget::actionRect(RectPx body, int index) noexcept {
    const float stripY = body.y + body.h - kStatusH;
    const float w = std::floor((body.w - 4.0f * kCardPad) / 3.0f);
    return RectPx{body.x + kCardPad + static_cast<float>(index) * (w + kCardPad), stripY + std::floor((kStatusH - kActionBtnH) * 0.5f),
                  w, kActionBtnH};
}

bool BrowserWidget::patternSelected(const BrowserState& s) noexcept {
    return s.cardSelected >= 0 && static_cast<std::size_t>(s.cardSelected) < s.patternCards;
}

void BrowserWidget::beginEdit(BrowserState& s, int card) noexcept {
    if (card < 0 || static_cast<std::size_t>(card) >= s.patternCards) return;
    s.editCard = card;
    s.editText = s.cards[static_cast<std::size_t>(card)].name;
    s.editAnchor = 0;                    // everything selected: typing replaces the old name
    s.editCursor = s.editText.size();
}

int BrowserWidget::cardAt(const BrowserState& s, RectPx body, float x, float y) noexcept {
    if (!pointInRect(listRect(body), x, y)) return -1;
    for (int i = 0; i < static_cast<int>(s.cards.size()); ++i) {
        if (pointInRect(cardRect(s, body, i), x, y)) return i;
    }
    return -1;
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
        s.pressCard = -1;
        s.editCard = -1;
        s.dragging = false;
        s.dragPatternId = -1;
        return;
    }

    // Renaming a pattern: the box owns the keyboard until Enter, Esc or a click elsewhere.
    if (s.editCard >= 0) {
        namespace te = textedit;
        const bool stale = s.tab != BrowserState::Tab::Clips || static_cast<std::size_t>(s.editCard) >= s.patternCards;
        const bool inBox = !stale && pointInRect(cardRect(s, body, s.editCard), mouse.x, mouse.y);
        const bool commit = rawMouse.enterKey || (mouse.leftPressed && !inBox);
        if (stale || rawMouse.deselectPressed) {   // Esc (or the card vanished): cancel
            s.editCard = -1;
            s.pressCard = -1;
        } else if (commit) {
            const ClipCard& c = s.cards[static_cast<std::size_t>(s.editCard)];
            if (s.editText.find_first_not_of(' ') != std::string::npos && s.editText != c.name) {
                s.renameReady = true;
                s.renamePatternId = c.patternId;
                s.renameText = s.editText;
            }
            s.editCard = -1;
        } else {
            std::string& txt = s.editText;
            std::size_t& cur = s.editCursor;
            std::size_t& anc = s.editAnchor;
            cur = std::min(cur, txt.size());
            anc = std::min(anc, txt.size());
            const bool extend = rawMouse.shiftHeld;
            if (rawMouse.selectAllPressed) te::selectAll(txt, cur, anc);
            if (rawMouse.text[0] != '\0') te::insert(txt, cur, anc, rawMouse.text, kMaxNameBytes);
            if (rawMouse.backspaceKey) te::backspace(txt, cur, anc);
            if (rawMouse.deleteKey) te::del(txt, cur, anc);
            if (rawMouse.leftKey) te::moveLeft(txt, cur, anc, extend);
            if (rawMouse.rightKey) te::moveRight(txt, cur, anc, extend);
            if (rawMouse.homeKey) te::moveHome(cur, anc, extend);
            if (rawMouse.endKey) te::moveEnd(txt, cur, anc, extend);
            s.pressCard = -1;   // the click that opened the box must not turn into a drag later
            return;   // a click inside the box does nothing more; everything else waits
        }
        if (stale || rawMouse.deselectPressed || rawMouse.enterKey) return;
        // (a click elsewhere committed: it still acts below)
    }

    // A drag in progress is followed with the raw mouse, even outside the panel.
    if (s.dragging || s.pressRow >= 0 || s.pressCard >= 0) {
        if (!rawMouse.leftDown) {   // let go
            if (s.dragging) {
                if (s.dragPatternId >= 0) {
                    s.dropPatternReady = true;
                    s.dropPatternId = s.dragPatternId;
                } else {
                    s.dropReady = true;
                    s.dropPath = s.dragPath;
                }
                s.dropX = rawMouse.x;
                s.dropY = rawMouse.y;
            }
            s.dragging = false;
            s.dragPatternId = -1;
            s.pressRow = -1;
            s.pressCard = -1;
            return;
        }
        if (!s.dragging && s.pressCard >= 0 && s.pressCard < static_cast<int>(s.cards.size())) {
            const float dx = rawMouse.x - s.pressX, dy = rawMouse.y - s.pressY;
            if (dx * dx + dy * dy >= kDragStartPx * kDragStartPx) {
                const ClipCard& c = s.cards[static_cast<std::size_t>(s.pressCard)];
                s.dragging = true;
                s.dragName = c.name;
                if (c.audio) {
                    s.dragPath = c.path;   // an audio card drags like a file: UiMain finds it in the pool
                    s.dragPatternId = -1;
                } else {
                    s.dragPath.clear();
                    s.dragPatternId = static_cast<int>(c.patternId);
                }
            }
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
                s.pressCard = -1;
                s.editCard = -1;
                s.scrollY = 0.0f;
                s.targetScrollY = 0.0f;
                s.sinceCards = 1000.0f;   // fresh cards next frame
                if (s.tab == BrowserState::Tab::Files) rescan(s);
            }
        }
    }
    // The wheel sets a target; the view glides to it.
    s.targetScrollY = std::clamp(s.targetScrollY, 0.0f, maxScroll(s, body));
    glideTo(s.scrollY, s.targetScrollY, dtSec);
    if (s.tab == BrowserState::Tab::Clips) {
        const RectPx list = listRect(body);
        s.scrollY = std::clamp(s.scrollY, 0.0f, maxScroll(s, body));
        if (pointInRect(list, mouse.x, mouse.y)) {
            if (mouse.wheelY != 0.0f && !mouse.ctrlHeld) {
                s.targetScrollY -= mouse.wheelY * scrollStep(kRowH * 3.0f, list.h);
            }
            if (mouse.leftPressed) {
                if (pointInRect(newPatternRect(s, body), mouse.x, mouse.y)) {
                    s.newPatternReady = true;
                } else {
                    const int card = cardAt(s, body, mouse.x, mouse.y);
                    if (card >= 0) {
                        const bool again = (s.cardSelected == card);
                        s.cardSelected = card;
                        if (again && mouse.leftDoubleClicked) beginEdit(s, card);   // patterns only
                        s.pressCard = card;
                        s.pressX = mouse.x;
                        s.pressY = mouse.y;
                    }
                }
            }
        }
        // Rename / Duplicate act on the selected pattern.
        if (mouse.leftPressed && patternSelected(s)) {
            if (pointInRect(actionRect(body, 0), mouse.x, mouse.y)) beginEdit(s, s.cardSelected);
            else if (pointInRect(actionRect(body, 1), mouse.x, mouse.y)) {
                s.duplicateReady = true;
                s.duplicatePatternId = s.cards[static_cast<std::size_t>(s.cardSelected)].patternId;
            } else if (pointInRect(actionRect(body, 2), mouse.x, mouse.y)) {
                s.deleteReady = true;
                s.deletePatternId = s.cards[static_cast<std::size_t>(s.cardSelected)].patternId;
            }
        }
        return;
    }
    if (s.tab == BrowserState::Tab::Plugins) {
        const RectPx list = listRect(body);
        s.scrollY = std::clamp(s.scrollY, 0.0f, maxScroll(s, body));
        if (pointInRect(list, mouse.x, mouse.y) && mouse.wheelY != 0.0f && !mouse.ctrlHeld) {
            s.targetScrollY -= mouse.wheelY * scrollStep(kRowH * 3.0f, list.h);
        }
        if (mouse.leftPressed && !s.pluginsScanning &&
            pointInRect(RectPx{list.x, list.y, list.w, kRowH}, mouse.x, mouse.y)) {
            s.rescanReady = true;
        }
        return;
    }
    if (s.tab != BrowserState::Tab::Files) return;

    const RectPx list = listRect(body);
    s.scrollY = std::clamp(s.scrollY, 0.0f, maxScroll(s, body));
    if (pointInRect(list, mouse.x, mouse.y)) {
        if (mouse.wheelY != 0.0f && !mouse.ctrlHeld) {
            s.targetScrollY -= mouse.wheelY * scrollStep(kRowH * 3.0f, list.h);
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

namespace {

// The CLIPS tab: PATTERNS (MIDI) cards, the dashed "+ new pattern" button, AUDIO CLIPS cards.
void renderCards(const Painter& paint, const TextPainter& words, const FontAtlas& font, const BrowserState& s, RectPx body) {
    using W = BrowserWidget;
    const RectPx list = W::listRect(body);
    const float lineH = font.ascent() - font.descent();
    const bool preview = list.w >= W::kMinPreviewPanelW;
    const float headX = list.x + W::kCardPad;
    const float headW = list.w - 2.0f * W::kCardPad - W::kScrollbarW;

    sectionHead(paint, words, font, "PATTERNS (MIDI)", headX, list.y - s.scrollY, headW, list);
    const RectPx nb = W::newPatternRect(s, body);
    dashedOutline(paint, nb, list, theme::kSoft);
    words.centred("+ new pattern", nb, list, theme::kSoft);
    sectionHead(paint, words, font, "AUDIO CLIPS", headX,
                list.y + audioHeadTop(s) - s.scrollY, headW, list);

    for (int i = 0; i < static_cast<int>(s.cards.size()); ++i) {
        const RectPx r = W::cardRect(s, body, i);
        if (r.y + r.h < list.y) continue;
        if (r.y > list.y + list.h) break;
        const ClipCard& c = s.cards[static_cast<std::size_t>(i)];
        if (i == s.cardSelected) paint.fill(r, list, theme::kGrid);
        paint.outline(r, list, theme::kInk);

        const float prevW = preview ? W::kPreviewW : 0.0f;
        const RectPx pv{r.x + r.w - prevW - 5.0f, r.y + 4.0f, prevW, r.h - 8.0f};
        const float textW = std::max(0.0f, r.w - prevW - (preview ? 16.0f : 12.0f));
        const RectPx textClip{r.x, std::max(r.y, list.y), textW + 6.0f, r.h};
        const bool linked = !c.audio && c.uses > 1;
        if (i == s.editCard) {
            // The name as a text box: selection, text, cursor.
            const RectPx box{r.x + 3.0f, r.y + 3.0f, std::max(10.0f, textW), lineH + 4.0f};
            paint.fill(box, list, theme::kPaper);
            paint.outline(box, list, theme::kInk);
            const RectPx inner{box.x + 1.0f, box.y, box.w - 2.0f, box.h};
            const std::size_t lo = std::min(s.editCursor, s.editAnchor), hi = std::max(s.editCursor, s.editAnchor);
            const float x0 = box.x + 4.0f;
            const float selA = font.measureTextWidth(s.editText.substr(0, lo).c_str());
            const float selB = font.measureTextWidth(s.editText.substr(0, hi).c_str());
            if (hi > lo) paint.fill(RectPx{x0 + selA, box.y + 2.0f, selB - selA, box.h - 4.0f}, inner, theme::kGrid);
            words.text(s.editText.c_str(), x0, box.y + 2.0f, inner, theme::kInk);
            const float cx = x0 + font.measureTextWidth(s.editText.substr(0, std::min(s.editCursor, s.editText.size())).c_str());
            paint.vLine(std::floor(cx), box.y + 2.0f, box.h - 4.0f, inner, theme::kInk);
        } else {
            words.text(c.name.c_str(), r.x + 6.0f, r.y + 5.0f, textClip, theme::kInk);
        }
        words.text(c.info.c_str(), r.x + 6.0f, r.y + 5.0f + lineH + 3.0f + (i == s.editCard ? 2.0f : 0.0f),
                   textClip, theme::kSoft);
        if (linked) {   // two linked squares, like on the timeline clips
            const ColorRgb ic = theme::kInk;
            const float ix = r.x + r.w - (preview ? W::kPreviewW + 5.0f : 0.0f) - 22.0f;
            const float iy = r.y + r.h - 12.0f;
            paint.outline(RectPx{ix, iy, 7.0f, 6.0f}, list, ic);
            paint.outline(RectPx{ix + 4.0f, iy, 7.0f, 6.0f}, list, ic);
        }
        if (!preview) continue;

        paint.outline(pv, list, theme::kGrid);
        if (!c.audio) {
            const float inner = pv.h - 4.0f;
            const float noteH = std::clamp(inner / 12.0f, 1.0f, 3.0f);
            for (const MiniNote& n : c.notes) {
                const float x0 = std::floor(pv.x + 2.0f + n.x0 * (pv.w - 4.0f));
                const float x1 = std::floor(pv.x + 2.0f + n.x1 * (pv.w - 4.0f));
                const float y = std::floor(pv.y + 2.0f + (1.0f - n.y) * (inner - noteH));
                paint.fill(RectPx{x0, y, std::max(1.0f, x1 - x0), noteH}, list, theme::kInk);
            }
        } else if (!c.peaks.empty()) {
            const float mid = pv.y + pv.h * 0.5f;
            const float half = pv.h * 0.5f - 2.0f;
            const std::size_t n = c.peaks.size();
            for (float x = 0.0f; x < pv.w - 4.0f; x += 1.0f) {
                const float p = c.peaks[std::min(n - 1, static_cast<std::size_t>(x / (pv.w - 4.0f) * static_cast<float>(n)))];
                const float h = std::max(1.0f, std::floor(p * half));
                paint.vLine(pv.x + 2.0f + x, mid - h, h * 2.0f, list, theme::kInk);
            }
        }
    }

    // The strip under the list: Rename and Duplicate (they act on the selected pattern).
    {
        const RectPx st{body.x, body.y + body.h - W::kStatusH, body.w, W::kStatusH};
        paint.fill(st, body, theme::kPaper);
        paint.hLine(st.x, st.y, st.w, body, theme::kGrid);
        const bool on = W::patternSelected(s);
        static const char* const kNames[3] = {"Rename", "Duplicate", "Delete"};
        static const char* const kShort[3] = {"Ren", "Dup", "Del"};   // when the full word does not fit
        for (int b = 0; b < 3; ++b) {
            const RectPx br = W::actionRect(body, b);
            paint.outline(br, body, on ? theme::kInk : theme::kGrid);
            const char* label = font.measureTextWidth(kNames[b]) + 8.0f <= br.w ? kNames[b] : kShort[b];
            words.centred(label, br, body, on ? theme::kInk : theme::kSoft);
        }
    }

    // Scroll bar (wheel only)
    const float maxS = W::maxScroll(s, body);
    if (maxS > 0.0f) {
        const float total = W::cardsHeight(s);
        const float len = std::max(14.0f, list.h * list.h / total);
        const float top = list.y + (list.h - len) * (s.scrollY / maxS);
        paint.fill(RectPx{list.x + list.w - W::kScrollbarW, top, W::kScrollbarW - 1.0f, len}, list, theme::kSoft);
    }
}

} // namespace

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

            if (s.tab == BrowserState::Tab::Clips) {
                renderCards(paint, words, font, s, body);
                return;
            }
            if (s.tab == BrowserState::Tab::Plugins) {
                const RectPx list = listRect(body);
                const RectPx button{list.x + 2.0f, list.y + 1.0f, list.w - 4.0f, kRowH - 2.0f};
                paint.outline(button, body, s.pluginsScanning ? theme::kSoft : theme::kInk);
                words.centred(s.pluginsScanning ? "Scanning..." : "Rescan", button, body,
                              s.pluginsScanning ? theme::kSoft : theme::kInk);
                const RectPx rows{list.x, list.y + kRowH, list.w, std::max(0.0f, list.h - kRowH)};
                if (s.plugins.empty()) {
                    drawWrapped(words, font, s.pluginsScanning ? "Looking for CLAP plugins..." :
                                "No CLAP effects found. AURA looks in ~/.clap, /usr/lib/clap, /usr/local/lib/clap, CLAP_PATH and the clap_path lines of settings.conf.",
                                rows, body, theme::kSoft, true, 4);
                }
                for (std::size_t i = 0; i < s.plugins.size(); ++i) {
                    const float y = rows.y + static_cast<float>(i) * kRowH - s.scrollY;
                    if (y + kRowH < rows.y) continue;
                    if (y >= rows.y + rows.h) break;
                    const float ty = y + (kRowH - lineH) * 0.5f;
                    const BrowserState::PluginRow& pr = s.plugins[i];
                    const float vw = rows.w > 190.0f ? font.measureTextWidth(pr.vendor.c_str()) + 8.0f : 0.0f;
                    words.text(fitTextEllipsis(font, pr.name.c_str(), rows.w - 12.0f - vw).c_str(), rows.x + 6.0f, ty, rows, theme::kInk);
                    if (vw > 0.0f) words.text(pr.vendor.c_str(), rows.x + rows.w - vw, ty, rows, theme::kSoft);
                }
                // Scroll bar (wheel only), under the Rescan row like the rows themselves
                const float maxS = maxScroll(s, body);
                if (maxS > 0.0f && rows.h > 0.0f) {
                    const float total = static_cast<float>(s.plugins.size()) * kRowH;
                    const float len = std::max(14.0f, rows.h * rows.h / total);
                    const float top = rows.y + (rows.h - len) * (s.scrollY / maxS);
                    paint.fill(RectPx{rows.x + rows.w - kScrollbarW, top, kScrollbarW - 1.0f, len}, rows, theme::kSoft);
                }
                return;
            }
            if (s.tab != BrowserState::Tab::Files) return;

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

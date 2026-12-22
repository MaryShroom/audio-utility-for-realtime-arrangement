#include "ui/Toast.hpp"
#include "ui/AuraTheme.hpp"
#include "ui/PaintKit.hpp"
#include "ui/TextWrap.hpp"

#include <algorithm>
#include <utility>

namespace aura::ui {

void ToastState::push(std::string text, ToastLevel level, float seconds) {
    if (text.empty()) return;
    Toast t;
    t.text = std::move(text);
    t.level = level;
    if (level == ToastLevel::Error) t.lifeSec = 0.0f;
    else if (seconds > 0.0f) t.lifeSec = seconds;
    else t.lifeSec = (level == ToastLevel::Warning) ? kWarningSec : kInfoSec;
    items.push_back(std::move(t));
    if (items.size() > kMaxToasts) items.erase(items.begin(), items.end() - static_cast<std::ptrdiff_t>(kMaxToasts));
}

std::vector<ToastWidget::Slot> ToastWidget::layout(const ToastState& s, const FontAtlas& font,
                                                   int viewportW, int viewportH) {
    std::vector<Slot> out;
    if (s.items.empty() || !font.isValid() || viewportW <= 0 || viewportH <= 0) return out;

    // Never wider than the window (a narrow window still shows the message, wrapped more).
    const float w = std::min(kWidth, std::max(40.0f, static_cast<float>(viewportW) - 2.0f * kMargin));
    const float textW = w - kBarW - 2.0f * kPadX;
    const float lineH = font.ascent() - font.descent();

    out.resize(s.items.size());
    float bottom = static_cast<float>(viewportH) - kMargin;   // the newest sits on the bottom edge
    for (std::size_t k = s.items.size(); k-- > 0;) {
        Slot& slot = out[k];
        slot.lines = wrapText(s.items[k].text, textW, kMaxLines,
                              [&](const std::string& str) { return font.measureTextWidth(str.c_str()); });
        const float h = std::max(1.0f, static_cast<float>(slot.lines.size())) * lineH + 2.0f * kPadY;
        slot.rect = RectPx{static_cast<float>(viewportW) - kMargin - w, bottom - h, w, h};
        bottom -= h + kGap;
    }
    return out;
}

bool ToastWidget::update(ToastState& s, const MouseInputState& mouse, float dtSec,
                         int viewportW, int viewportH, const FontAtlas& font) {
    if (s.items.empty()) return false;

    bool used = false;
    if (mouse.leftPressed) {
        const std::vector<Slot> slots = layout(s, font, viewportW, viewportH);
        for (std::size_t k = 0; k < slots.size(); ++k) {
            if (s.items[k].level == ToastLevel::Error && pointInRect(slots[k].rect, mouse.x, mouse.y)) {
                s.items[k].ageSec = -1.0f;   // marked: removed below
                s.items[k].lifeSec = 0.5f;
                used = true;
                break;
            }
        }
    }

    for (Toast& t : s.items) {
        if (t.ageSec >= 0.0f) t.ageSec += dtSec;
    }
    s.items.erase(std::remove_if(s.items.begin(), s.items.end(),
                                 [](const Toast& t) {
                                     return t.ageSec < 0.0f || (t.lifeSec > 0.0f && t.ageSec >= t.lifeSec);
                                 }),
                  s.items.end());
    return used;
}

void ToastWidget::render(QuadBatch& batch, const ToastState& s, const FontAtlas& font,
                         std::vector<GlyphQuadPx>& scratch, int viewportW, int viewportH) {
    const std::vector<Slot> slots = layout(s, font, viewportW, viewportH);
    if (slots.empty()) return;

    const paintkit::Painter paint{batch, viewportW, viewportH};
    const paintkit::TextPainter text{paint, font, scratch};
    const RectPx screen{0.0f, 0.0f, static_cast<float>(viewportW), static_cast<float>(viewportH)};
    const float lineH = font.ascent() - font.descent();

    for (std::size_t k = 0; k < slots.size(); ++k) {
        const Toast& t = s.items[k];
        const RectPx& r = slots[k].rect;

        // The last kFadeSec of a life: faint colours (the renderer has no alpha). Errors wait for a click.
        const bool fading = t.lifeSec > 0.0f && t.lifeSec - t.ageSec < kFadeSec;
        const ColorRgb bar = fading ? theme::kGrid
                           : t.level == ToastLevel::Error ? theme::kLoud
                           : t.level == ToastLevel::Warning ? theme::kInk
                                                            : theme::kSoft;
        const ColorRgb edge = fading ? theme::kSoft : theme::kInk;
        paint.fill(RectPx{r.x + 3.0f, r.y + 3.0f, r.w, r.h}, screen, fading ? theme::kGrid : theme::kSoft);   // offset shadow, like the menus
        paint.fill(r, screen, theme::kPaper);
        paint.outline(r, screen, edge);
        paint.fill(RectPx{r.x + 1.0f, r.y + 1.0f, kBarW, r.h - 2.0f}, screen, bar);

        float y = r.y + kPadY;
        for (const std::string& line : slots[k].lines) {
            text.text(line.c_str(), r.x + kBarW + kPadX, y, r, fading ? theme::kSoft : theme::kInk);
            y += lineH;
        }
    }
}

} // namespace aura::ui

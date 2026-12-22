#pragma once

#include "ui/FontAtlas.hpp"
#include "ui/Layout2D.hpp"
#include "ui/QuadBatch.hpp"
#include "ui/TextDraw.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace aura::ui {

enum class ToastLevel : std::uint8_t { Info, Warning, Error };

struct Toast {
    std::string text;
    ToastLevel level{ToastLevel::Info};
    float ageSec{0.0f};
    float lifeSec{0.0f};   // 0 = stays until clicked
};

// App-wide messages: a stack of small boxes in the bottom right corner of the window.
// Info and warnings fade away by themselves and let clicks through. An error stays until it is
// clicked (that click does nothing else).
struct ToastState {
    static constexpr std::size_t kMaxToasts = 5;   // more than this: the oldest goes
    static constexpr float kInfoSec = 3.0f;
    static constexpr float kWarningSec = 6.0f;

    std::vector<Toast> items;   // oldest first, drawn bottom up

    // `seconds` > 0 sets how long an info or warning stays (default kInfoSec / kWarningSec).
    // It is ignored for errors, which stay until clicked.
    void push(std::string text, ToastLevel level = ToastLevel::Info, float seconds = 0.0f);
};

class ToastWidget {
public:
    static constexpr float kWidth = 300.0f;
    static constexpr float kMargin = 12.0f;     // from the window edge
    static constexpr float kPadX = 10.0f;
    static constexpr float kPadY = 6.0f;
    static constexpr float kGap = 6.0f;         // between boxes
    static constexpr float kBarW = 4.0f;        // the level colour on the left edge
    static constexpr float kFadeSec = 0.4f;     // fade out at the end of a life
    static constexpr std::size_t kMaxLines = 4;

    // Ages the toasts, drops the finished ones, and dismisses an error that was clicked. Returns true
    // when a click was used for that (the caller must not pass it on).
    static bool update(ToastState& s, const MouseInputState& mouse, float dtSec,
                       int viewportW, int viewportH, const FontAtlas& font);

    // Needs batch.begin() beforehand and flush() after. Draw it last in the frame.
    static void render(QuadBatch& batch, const ToastState& s, const FontAtlas& font,
                       std::vector<GlyphQuadPx>& scratch, int viewportW, int viewportH);

    // One box, as laid out for the current window size and font.
    struct Slot {
        RectPx rect{};
        std::vector<std::string> lines;
    };
    [[nodiscard]] static std::vector<Slot> layout(const ToastState& s, const FontAtlas& font,
                                                  int viewportW, int viewportH);
};

} // namespace aura::ui

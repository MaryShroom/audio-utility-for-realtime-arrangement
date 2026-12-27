#pragma once

#include "ui/InspectorWidget.hpp"
#include "ui/Layout2D.hpp"
#include "ui/FontAtlas.hpp"
#include "ui/TextDraw.hpp"

#include <array>
#include <vector>

namespace aura::ui {

class QuadBatch;

// The FX tab of the bottom panel: the settings of one effect of the chain the inspector shows,
// as wide sliders. It reads the effects from `InspectorState::view` and reports what the user did
// through the same flags the inspector's FX list uses (fxParamReady, fxCommitReady, ...), so UiMain
// handles both the same way (one gesture = one undo step).
class FxPanelWidget {
public:
    static constexpr float kPad = 8.0f;
    static constexpr float kRowH = 22.0f;      // the header and every slider
    static constexpr float kRowPitch = 26.0f;  // row to row
    static constexpr float kStepW = 22.0f;     // the < and > buttons
    static constexpr float kOnW = 34.0f;
    static constexpr float kOpenW = 130.0f;
    static constexpr float kMinColW = 200.0f;  // sliders sit in as many columns as fit
    static constexpr float kColGap = 10.0f;

    // The slot the tab shows: `sel` if an effect is in it, else the first effect, else -1.
    [[nodiscard]] static int selected(const InspectorView& v, int sel) noexcept;

    struct Geo {
        int slot{-1};              // the effect shown (-1: none, only `message` is set)
        RectPx message{};          // "No track selected." / "No effects."
        RectPx prev{}, next{}, name{}, on{};
        RectPx open{};             // plugins with a window of their own
        RectPx sidechain{};        // plugins with a sidechain input: picks the track it listens to
        std::array<RectPx, 4> param{};
        int params{0};
    };
    [[nodiscard]] static Geo geo(RectPx content, const InspectorView& v, int sel) noexcept;

    static void update(InspectorState& s, const MouseInputState& mouse, RectPx content) noexcept;

    void render(QuadBatch& batch, const InspectorState& s, const FontAtlas& font, std::vector<GlyphQuadPx>& glyphScratch,
                RectPx content, int viewportW, int viewportH, ScissorGuard::GlEnableFn glEnableFn,
                ScissorGuard::GlDisableFn glDisableFn, ScissorGuard::GlScissorFn glScissorFn) const noexcept;
};

} // namespace aura::ui

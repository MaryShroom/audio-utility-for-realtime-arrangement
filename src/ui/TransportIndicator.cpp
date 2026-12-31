#include "ui/TransportIndicator.hpp"
#include "ui/QuadBatch.hpp"
#include "ui/Layout2D.hpp"
#include "ui/Icons.hpp"
#include "ui/AuraTheme.hpp"

#include <algorithm>
#include <cmath>

namespace aura::ui {

namespace {
    constexpr float kRowH = 30.0f;   // height of every control in the transport bar
}

TransportButtonRects TransportIndicator::computeButtonRects(
    RectPx bounds,
    int viewportW,
    int viewportH
) noexcept {
    TransportButtonRects out{};
    if (viewportW <= 0 || viewportH <= 0 || bounds.w <= 0.0f || bounds.h <= 0.0f) {
        return out;
    }

    const float pad = std::min(6.0f, bounds.h * 0.15f);
    const float innerX = bounds.x + pad;
    const float innerW = std::max(0.0f, bounds.w - 2.0f * pad);
    const float innerH = std::max(0.0f, bounds.h - 2.0f * pad);
    if (innerW <= 0.0f || innerH <= 0.0f) {
        return out;
    }

    // View toggles: right-aligned, on the same row as the time boxes. Skipped on a narrow bar.
    constexpr float kViewW = 24.0f;
    constexpr float kViewGap = 3.0f;
    constexpr float kViewMargin = 10.0f;
    constexpr float kSettingsGap = 7.0f;   // sets the settings button apart from the toggles
    constexpr float kMinBarW = 520.0f;
    constexpr float kMinBarWTheme = 560.0f;   // the theme button goes first on a narrow bar

    float rightLimit = innerX + innerW;
    if (bounds.w >= kMinBarW && bounds.h >= kRowH + 4.0f) {
        const float viewY = bounds.y + (bounds.h - kRowH) * 0.5f;
        const float total = 3.0f * kViewW + 2.0f * kViewGap;
        const float startX = bounds.x + bounds.w - kViewMargin - total;
        const RectPx settingsRect{startX - kSettingsGap - kViewW, viewY, kViewW, kRowH};
        if (settingsRect.x > innerX + 4.0f) {
            out.settings = settingsRect;
            out.viewLeft = RectPx{startX, viewY, kViewW, kRowH};
            out.viewBottom = RectPx{startX + (kViewW + kViewGap), viewY, kViewW, kRowH};
            out.viewRight = RectPx{startX + 2.0f * (kViewW + kViewGap), viewY, kViewW, kRowH};
            rightLimit = std::min(rightLimit, out.settings.x - kSettingsGap);
            const RectPx themeRect{out.settings.x - kViewGap - kViewW, viewY, kViewW, kRowH};
            if (bounds.w >= kMinBarWTheme && themeRect.x > innerX + 4.0f) {
                out.theme = themeRect;
                rightLimit = std::min(rightLimit, out.theme.x - kSettingsGap);
            }
        }
    }

    // Undo / redo / Render...: left of the theme (or settings) button, if the time boxes and a short
    // meter still fit to their left. The time boxes end about 12 + 304 px past the transport buttons.
    {
        constexpr float kUndoW = 24.0f, kRenderW = 74.0f, kGroupGap = 6.0f, kMeterRoom = 40.0f;
        const float zoneLeft = out.theme.w > 0.0f ? out.theme.x : (out.settings.w > 0.0f ? out.settings.x : 0.0f);
        if (zoneLeft > 0.0f) {
            const float viewY = bounds.y + (bounds.h - kRowH) * 0.5f;
            const float btnW0 = std::clamp(innerH, 20.0f, 32.0f);
            const float leftEnd = innerX + 4.0f + 6.0f * (btnW0 + 5.0f) + 12.0f + 304.0f + kMeterRoom;
            float x = zoneLeft - kSettingsGap;
            const float pairW = 2.0f * kUndoW + kViewGap;
            const bool withRender = x - (kRenderW + kGroupGap + pairW) >= leftEnd;
            const bool withPair = withRender || x - pairW >= leftEnd;
            if (withRender) {
                out.render = RectPx{x - kRenderW, viewY, kRenderW, kRowH};
                x = out.render.x - kGroupGap;
            }
            if (withPair) {
                out.redo = RectPx{x - kUndoW, viewY, kUndoW, kRowH};
                out.undo = RectPx{out.redo.x - kViewGap - kUndoW, viewY, kUndoW, kRowH};
            }
        }
    }

    // Same row as the time boxes and the view toggles: 30 px tall, centred in the bar.
    const float rowH = std::min(kRowH, innerH);
    const float rowY = bounds.y + (bounds.h - rowH) * 0.5f;
    const float btnW = std::clamp(innerH, 20.0f, 32.0f);
    const float btnGap = 5.0f;
    float cursorX = innerX + 4.0f;

    auto takeSlot = [&](float& x) noexcept -> RectPx {
        if (x + btnW > rightLimit) return RectPx{};
        const RectPx r{x, rowY, btnW, rowH};
        x += btnW + btnGap;
        return r;
    };

    out.play = takeSlot(cursorX);
    out.pause = takeSlot(cursorX);
    out.stop = takeSlot(cursorX);
    out.record = takeSlot(cursorX);
    out.autoRec = takeSlot(cursorX);    // right next to RECORD: both record
    out.metronome = takeSlot(cursorX);
    out.pianoKeys = takeSlot(cursorX);

    return out;
}

void TransportIndicator::render(
    QuadBatch& batch,
    const UiSnapshot& snapshot,
    bool metronomeEnabled,
    RectPx bounds,
    int viewportW,
    int viewportH,
    const MouseInputState& mouse,
    PanelVisibility views,
    bool settingsOpen,
    TransportExtras extras
) const noexcept {
    if (viewportW <= 0 || viewportH <= 0 || bounds.w <= 0.0f || bounds.h <= 0.0f) return;

    const TransportButtonRects buttons = computeButtonRects(bounds, viewportW, viewportH);
    const float pad = std::min(6.0f, bounds.h * 0.15f);
    const float innerW = std::max(0.0f, bounds.w - 2.0f * pad);
    const float innerH = std::max(0.0f, bounds.h - 2.0f * pad);
    if (innerW <= 0.0f || innerH <= 0.0f) return;

    // AuraUi-inspired light-paper top bar background
    addRectPx(batch, bounds, viewportW, viewportH, theme::kBar.r, theme::kBar.g, theme::kBar.b);

    auto mix = [](ColorRgb a, ColorRgb b, float t) noexcept {
        return ColorRgb{a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
    };

    // Paper button with an ink outline. "Active" inverts it (ink fill, paper icon), the same
    // language as the SNAP buttons. Hovering tints it, pressing tints it more. Returns the
    // colour the icon should use.
    auto drawButton = [&](RectPx rect, bool active, ColorRgb idleFill) noexcept -> IconStyle {
        if (rect.w <= 0.0f || rect.h <= 0.0f) return IconStyle{theme::kInk};

        const bool hot = pointInRect(rect, mouse.x, mouse.y);
        const bool pressed = hot && mouse.leftDown;
        ColorRgb fill = active ? theme::kInk : idleFill;
        if (hot) {
            fill = mix(fill, active ? theme::kShade : theme::kSoft, pressed ? 0.35f : 0.18f);
        }

        addRectPx(batch, rect, viewportW, viewportH, fill.r, fill.g, fill.b);
        emitRectOutlinePx(batch, rect, viewportW, viewportH, 1.0f,
                          theme::kInk.r, theme::kInk.g, theme::kInk.b);
        return IconStyle{active ? theme::kPaper : theme::kInk};
    };

    drawPlayIcon(batch, buttons.play, viewportW, viewportH,
                 drawButton(buttons.play, snapshot.playing, theme::kPaper));
    drawPauseIcon(batch, buttons.pause, viewportW, viewportH,
                  drawButton(buttons.pause, snapshot.paused, theme::kPaper));

    // Stop is "lit" while idle. A solid black square at rest would be too heavy, so it sinks
    // into a soft grey instead.
    const bool stopped = !snapshot.playing && !snapshot.paused;
    drawStopIcon(batch, buttons.stop, viewportW, viewportH,
                 drawButton(buttons.stop, false, stopped ? theme::kGrid : theme::kPaper));

    // RECORD: lit while a take runs; UiRenderer draws the red dot (it owns the icon atlas).
    (void)drawButton(buttons.record, extras.recording, theme::kPaper);

    // AUTO: lit while on; a small automation curve, red like the RECORD dot.
    (void)drawButton(buttons.autoRec, extras.autoRecord, theme::kPaper);
    drawAutomationIcon(batch, buttons.autoRec, viewportW, viewportH, IconStyle{theme::kLoud});

    drawMetronomeIcon(batch, buttons.metronome, viewportW, viewportH, metronomeEnabled,
                      drawButton(buttons.metronome, metronomeEnabled, theme::kPaper));

    // PIANO: lit while the keyboard plays notes; then UiRenderer writes the octave on it instead of the icon.
    const IconStyle pianoStyle = drawButton(buttons.pianoKeys, extras.pianoKeys, theme::kPaper);
    if (!extras.pianoKeys) drawPianoIcon(batch, buttons.pianoKeys, viewportW, viewportH, pianoStyle);

    drawSettingsIcon(batch, buttons.settings, viewportW, viewportH,
                     drawButton(buttons.settings, settingsOpen, theme::kPaper));

    // Greyed icons when there is nothing to undo / redo (the buttons still draw, like a disabled control).
    (void)drawButton(buttons.undo, false, theme::kPaper);
    drawUndoIcon(batch, buttons.undo, viewportW, viewportH, IconStyle{extras.canUndo ? theme::kInk : theme::kSoft});
    (void)drawButton(buttons.redo, false, theme::kPaper);
    drawRedoIcon(batch, buttons.redo, viewportW, viewportH, IconStyle{extras.canRedo ? theme::kInk : theme::kSoft});
    // Render...: the label is drawn by UiRenderer (it owns the font); while rendering the button is lit.
    (void)drawButton(buttons.render, extras.renderProgress >= 0.0f, theme::kPaper);

    drawThemeIcon(batch, buttons.theme, viewportW, viewportH,
                  drawButton(buttons.theme, false, theme::kPaper));

    drawPanelToggleIcon(batch, buttons.viewLeft, viewportW, viewportH, PanelEdge::Left, views.left,
                        drawButton(buttons.viewLeft, false, theme::kPaper));
    drawPanelToggleIcon(batch, buttons.viewBottom, viewportW, viewportH, PanelEdge::Bottom, views.bottom,
                        drawButton(buttons.viewBottom, false, theme::kPaper));
    drawPanelToggleIcon(batch, buttons.viewRight, viewportW, viewportH, PanelEdge::Right, views.right,
                        drawButton(buttons.viewRight, false, theme::kPaper));
}

} // namespace aura::ui

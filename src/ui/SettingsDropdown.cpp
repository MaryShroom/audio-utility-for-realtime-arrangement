#include "ui/SettingsDropdown.hpp"
#include "ui/PaintKit.hpp"

#include <algorithm>
#include <cstdio>

namespace aura::ui {

SettingsDropdown::Geometry SettingsDropdown::computeGeometry(RectPx button, int viewportW, std::size_t midiFound) noexcept {
    constexpr float kW = 232.0f;
    constexpr float kPadX = 10.0f;
    constexpr float kLabelH = 20.0f;
    constexpr float kBtnH = 24.0f;
    constexpr float kBtnGap = 4.0f;

    Geometry g{};
    if (button.w <= 0.0f || button.h <= 0.0f) return g;

    // Right edge lines up with the button, but stays inside the window.
    const float maxX = std::max(4.0f, static_cast<float>(viewportW) - kW - 4.0f);
    const float x = std::clamp(button.x + button.w - kW, 4.0f, maxX);
    const float top = button.y + button.h + 6.0f;
    const float innerX = x + kPadX;
    const float innerW = kW - 2.0f * kPadX;
    const float btnW = (innerW - 3.0f * kBtnGap) / 4.0f;

    float y = top + 6.0f;
    g.fpsLabel = RectPx{innerX, y, innerW, kLabelH};
    y += kLabelH;
    for (std::size_t i = 0; i < g.fps.size(); ++i) {
        g.fps[i] = RectPx{innerX + static_cast<float>(i) * (btnW + kBtnGap), y, btnW, kBtnH};
    }
    y += kBtnH + 8.0f;
    g.idleLabel = RectPx{innerX, y, innerW, kLabelH};
    y += kLabelH;
    for (std::size_t i = 0; i < g.idle.size(); ++i) {
        g.idle[i] = RectPx{innerX + static_cast<float>(i) * (btnW + kBtnGap), y, btnW, kBtnH};
    }
    y += kBtnH + 8.0f;
    g.themeLabel = RectPx{innerX, y, innerW, kLabelH};
    y += kLabelH;
    const float themeW = (innerW - 2.0f * kBtnGap) / 3.0f;
    for (std::size_t i = 0; i < g.theme.size(); ++i) {
        g.theme[i] = RectPx{innerX + static_cast<float>(i) * (themeW + kBtnGap), y, themeW, kBtnH};
    }
    y += kBtnH + 8.0f;
    g.menuButton = RectPx{innerX, y, innerW, kBtnH};
    y += kBtnH + kBtnGap;
    g.clickButton = RectPx{innerX, y, innerW, kBtnH};
    y += kBtnH + kBtnGap;
    g.recordButton = RectPx{innerX, y, innerW, kBtnH};
    y += kBtnH + kBtnGap;
    g.monitorButton = RectPx{innerX, y, innerW, kBtnH};
    y += kBtnH + kBtnGap;
    g.countInButton = RectPx{innerX, y, innerW, kBtnH};
    y += kBtnH + 8.0f;
    g.midiLabel = RectPx{innerX, y, innerW, kLabelH};
    y += kLabelH;
    g.midiRows = std::min(midiFound, Geometry::kMaxMidiRows);
    for (std::size_t i = 0; i < g.midiRows; ++i) {
        g.midi[i] = RectPx{innerX, y, innerW, kBtnH};
        y += kBtnH + kBtnGap;
    }
    if (g.midiRows == 0) y += kLabelH;   // (the "none found" line)
    y += 6.0f;
    g.note = RectPx{innerX, y, innerW, 14.0f};
    y += 14.0f + 6.0f;

    g.panel = RectPx{x, top, kW, y - top};
    return g;
}

bool SettingsDropdown::update(SettingsDropdownState& state, const MouseInputState& mouse,
                              RectPx button, int viewportW, AppSettings& settings) noexcept {
    // No button (bar too narrow) means nothing to hang the box from.
    if (button.w <= 0.0f) {
        state.open = false;
        return false;
    }

    if (state.open && mouse.deselectPressed) {   // Esc
        state.open = false;
        return false;
    }
    if (!mouse.leftPressed) return false;

    if (pointInRect(button, mouse.x, mouse.y)) {
        state.open = !state.open;
        return false;
    }
    if (!state.open) return false;

    const Geometry g = computeGeometry(button, viewportW, settings.midiFound.names.size());
    if (!pointInRect(g.panel, mouse.x, mouse.y)) {
        state.open = false;
        return false;
    }

    bool changed = false;
    for (std::size_t i = 0; i < g.fps.size(); ++i) {
        if (pointInRect(g.fps[i], mouse.x, mouse.y) && settings.maxFps != kFpsChoices[i]) {
            settings.maxFps = kFpsChoices[i];
            changed = true;
        }
    }
    for (std::size_t i = 0; i < g.idle.size(); ++i) {
        if (pointInRect(g.idle[i], mouse.x, mouse.y) && settings.idleWaitMs != kIdleChoices[i]) {
            settings.idleWaitMs = kIdleChoices[i];
            changed = true;
        }
    }
    for (std::size_t i = 0; i < g.theme.size(); ++i) {
        if (pointInRect(g.theme[i], mouse.x, mouse.y) && settings.theme != static_cast<int>(i)) {
            settings.theme = static_cast<int>(i);
            changed = true;
        }
    }
    if (pointInRect(g.menuButton, mouse.x, mouse.y)) {
        settings.menusOwnWindow = !settings.menusOwnWindow;
        changed = true;
    }
    if (pointInRect(g.clickButton, mouse.x, mouse.y)) {
        settings.clickFollowsSound = !settings.clickFollowsSound;
        changed = true;
    }
    if (pointInRect(g.recordButton, mouse.x, mouse.y)) {
        settings.recordInput = (settings.recordInput + 1) % 3;
        changed = true;
    }
    if (pointInRect(g.monitorButton, mouse.x, mouse.y)) {
        settings.monitorInput = !settings.monitorInput;
        changed = true;
    }
    if (pointInRect(g.countInButton, mouse.x, mouse.y)) {
        settings.countInBars = (settings.countInBars + 1) % 3;
        changed = true;
    }
    for (std::size_t i = 0; i < g.midiRows; ++i) {   // a controller: on = connected (and again after a restart)
        if (!pointInRect(g.midi[i], mouse.x, mouse.y)) continue;
        const std::string& name = settings.midiFound.names[i];
        const auto it = std::find(settings.midiControllers.begin(), settings.midiControllers.end(), name);
        if (it != settings.midiControllers.end()) settings.midiControllers.erase(it);
        else if (settings.midiControllers.size() < 32) settings.midiControllers.push_back(name);
        changed = true;
    }
    return changed;
}

void SettingsDropdown::render(QuadBatch& batch, const AppSettings& settings, const MouseInputState& mouse,
                              const FontAtlas& font, const FontAtlas& smallFont,
                              std::vector<GlyphQuadPx>& scratch,
                              RectPx button, int viewportW, int viewportH) noexcept {
    const Geometry g = computeGeometry(button, viewportW, settings.midiFound.names.size());
    if (g.panel.w <= 0.0f) return;

    const paintkit::Painter paint{batch, viewportW, viewportH};
    const paintkit::TextPainter text{paint, font, scratch};
    const paintkit::TextPainter small{paint, smallFont, scratch};
    const RectPx screen{0.0f, 0.0f, static_cast<float>(viewportW), static_cast<float>(viewportH)};

    // Offset shadow, then paper with an ink border.
    paint.fill(RectPx{g.panel.x + 3.0f, g.panel.y + 3.0f, g.panel.w, g.panel.h}, screen, theme::kSoft);
    paint.fill(g.panel, screen, theme::kPaper);
    paint.outline(g.panel, screen, theme::kInk);

    auto choice = [&](RectPx r, int value, bool selected) noexcept {
        ColorRgb fill = selected ? theme::kInk : theme::kPaper;
        if (!selected && pointInRect(r, mouse.x, mouse.y)) fill = theme::kGrid;
        paint.fill(r, screen, fill);
        paint.outline(r, screen, theme::kInk);

        char buf[8]{};
        std::snprintf(buf, sizeof(buf), "%d", value);
        text.centred(buf, r, screen, selected ? theme::kPaper : theme::kInk);
    };

    text.text("Max FPS", g.fpsLabel.x, g.fpsLabel.y, screen, theme::kInk);
    for (std::size_t i = 0; i < g.fps.size(); ++i) {
        choice(g.fps[i], kFpsChoices[i], settings.maxFps == kFpsChoices[i]);
    }

    text.text("Idle wait (ms)", g.idleLabel.x, g.idleLabel.y, screen, theme::kInk);
    for (std::size_t i = 0; i < g.idle.size(); ++i) {
        choice(g.idle[i], kIdleChoices[i], settings.idleWaitMs == kIdleChoices[i]);
    }

    text.text("Theme", g.themeLabel.x, g.themeLabel.y, screen, theme::kInk);
    for (std::size_t i = 0; i < g.theme.size(); ++i) {
        const bool selected = settings.theme == static_cast<int>(i);
        ColorRgb fill = selected ? theme::kInk : theme::kPaper;
        if (!selected && pointInRect(g.theme[i], mouse.x, mouse.y)) fill = theme::kGrid;
        paint.fill(g.theme[i], screen, fill);
        paint.outline(g.theme[i], screen, theme::kInk);
        text.centred(theme::themeName(static_cast<theme::ThemeId>(i)), g.theme[i], screen,
                     selected ? theme::kPaper : theme::kInk);
    }

    {
        const bool own = settings.menusOwnWindow;
        const bool hot = pointInRect(g.menuButton, mouse.x, mouse.y);
        paint.fill(g.menuButton, screen, hot ? theme::kGrid : theme::kPaper);
        paint.outline(g.menuButton, screen, theme::kInk);
        text.centred(own ? "Menus: own window" : "Menus: in window", g.menuButton, screen, theme::kInk);
    }

    {
        const bool hot = pointInRect(g.clickButton, mouse.x, mouse.y);
        paint.fill(g.clickButton, screen, hot ? theme::kGrid : theme::kPaper);
        paint.outline(g.clickButton, screen, theme::kInk);
        text.centred(settings.clickFollowsSound ? "Click: follows the sound" : "Click: on the playhead",
                     g.clickButton, screen, theme::kInk);
    }

    {
        const bool hot = pointInRect(g.recordButton, mouse.x, mouse.y);
        paint.fill(g.recordButton, screen, hot ? theme::kGrid : theme::kPaper);
        paint.outline(g.recordButton, screen, theme::kInk);
        const char* names[3] = {"Record input: both channels", "Record input: left channel", "Record input: right channel"};
        text.centred(names[std::clamp(settings.recordInput, 0, 2)], g.recordButton, screen, theme::kInk);
    }

    {
        const bool hot = pointInRect(g.monitorButton, mouse.x, mouse.y);
        paint.fill(g.monitorButton, screen, hot ? theme::kGrid : theme::kPaper);
        paint.outline(g.monitorButton, screen, theme::kInk);
        text.centred(settings.monitorInput ? "Monitor input: on (headphones)" : "Monitor input: off", g.monitorButton, screen, theme::kInk);
    }

    {
        const bool hot = pointInRect(g.countInButton, mouse.x, mouse.y);
        paint.fill(g.countInButton, screen, hot ? theme::kGrid : theme::kPaper);
        paint.outline(g.countInButton, screen, theme::kInk);
        const char* names[3] = {"Count-in: off", "Count-in: 1 bar", "Count-in: 2 bars"};
        text.centred(names[std::clamp(settings.countInBars, 0, 2)], g.countInButton, screen, theme::kInk);
    }

    text.text("MIDI controllers", g.midiLabel.x, g.midiLabel.y, screen, theme::kInk);
    if (g.midiRows == 0) {
        small.text(settings.midiAvailable ? "None found. Plug one in: it shows up here." : "No MIDI sequencer on this system.",
                   g.midiLabel.x, g.midiLabel.y + 22.0f, screen, theme::kShade);
    }
    for (std::size_t i = 0; i < g.midiRows; ++i) {
        const std::string& name = settings.midiFound.names[i];
        const bool on = std::find(settings.midiControllers.begin(), settings.midiControllers.end(), name) != settings.midiControllers.end();
        ColorRgb fill = on ? theme::kInk : theme::kPaper;
        if (!on && pointInRect(g.midi[i], mouse.x, mouse.y)) fill = theme::kGrid;
        paint.fill(g.midi[i], screen, fill);
        paint.outline(g.midi[i], screen, theme::kInk);
        // (cut a long name to fit: about 7 pixels a letter)
        const std::size_t maxChars = static_cast<std::size_t>(std::max(8.0f, g.midi[i].w / 7.5f));
        std::string shown = name.size() > maxChars ? name.substr(0, maxChars - 3) + "..." : name;
        text.centred(shown.c_str(), g.midi[i], screen, on ? theme::kPaper : theme::kInk);
    }

    small.text("VSync caps FPS at the screen refresh rate.", g.note.x, g.note.y, screen, theme::kShade);
}

} // namespace aura::ui

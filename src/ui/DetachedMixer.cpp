#include "ui/DetachedMixer.hpp"

#include "ui/AuraTheme.hpp"
#include "ui/BottomPanel.hpp"

#include <SDL2/SDL.h>

namespace aura::ui {

namespace {

// glEnable / glDisable / glScissor, found through SDL so the widgets can clip their content.
struct ScissorProcs {
    ScissorGuard::GlEnableFn enable{nullptr};
    ScissorGuard::GlDisableFn disable{nullptr};
    ScissorGuard::GlScissorFn scissor{nullptr};
    bool tried{false};
};

// Where the mixer goes: under the pin strip, or in the whole window where there is no pin button
// (native Wayland), so no empty strip takes 22 px away.
RectPx mixerBody(int w, int h) noexcept {
    return OsWindow::alwaysOnTopWorks() ? BottomPanel::osWindowBodyRect(w, h) : BottomPanel::osWindowInnerRect(w, h);
}

void loadScissor(ScissorProcs& p) noexcept {
    if (p.tried) return;
    p.tried = true;
    p.enable = reinterpret_cast<ScissorGuard::GlEnableFn>(SDL_GL_GetProcAddress("glEnable"));
    p.disable = reinterpret_cast<ScissorGuard::GlDisableFn>(SDL_GL_GetProcAddress("glDisable"));
    p.scissor = reinterpret_cast<ScissorGuard::GlScissorFn>(SDL_GL_GetProcAddress("glScissor"));
    if (p.enable == nullptr || p.disable == nullptr || p.scissor == nullptr) {
        p.enable = nullptr;
        p.disable = nullptr;
        p.scissor = nullptr;
    }
}

} // namespace

bool DetachedMixer::open(int x, int y, int width, int height) noexcept {
    state_ = MixerState{};
    return window_.open("AURA - Mixer", x, y, width, height);
}

void DetachedMixer::update(float dtSec, Mixer& mixer, AudioEngine& engine, bool inputBlocked) noexcept {
    if (!window_.isOpen()) return;
    window_.pollModifiers();
    const int w = window_.drawableWidth();
    const int h = window_.drawableHeight();
    MouseInputState m = window_.mouse();
    const bool pressedNow = m.leftPressed || m.rightPressed;
    if (inputBlocked) {
        m = MouseInputState{};
        m.x = m.y = -10000.0f;
    }
    // The strip on top holds the pin button; the mixer fills what is under it.
    if (OsWindow::alwaysOnTopWorks() && BottomPanel::osPinClicked(m, BottomPanel::osWindowStripRect(w, h))) {
        window_.setAlwaysOnTop(!window_.alwaysOnTop());
    }
    MixerWidget::update(state_, m, dtSec, mixerBody(w, h), mixer, engine);
    window_.endInput();
    pressed_ = pressedNow && state_.menuTrack < 0;   // (the right-click that opens a menu is not "away from" it)

    if (state_.menuTrack >= 0) {
        // Window pixels to screen position: the window's own origin, and its pixel scale.
        int wx = 0, wy = 0, ww = 0, wh = 0;
        window_.placement(wx, wy, ww, wh);
        const float sx = w > 0 ? static_cast<float>(ww) / static_cast<float>(w) : 1.0f;
        const float sy = h > 0 ? static_cast<float>(wh) / static_cast<float>(h) : 1.0f;
        menuTrack_ = state_.menuTrack;
        menuScreenX_ = wx + static_cast<int>(state_.menuX * sx);
        menuScreenY_ = wy + static_cast<int>(state_.menuY * sy);
        state_.menuTrack = -1;
    }
}

bool DetachedMixer::takeMenuRequest(int& track, int& screenX, int& screenY) noexcept {
    if (menuTrack_ < 0) return false;
    track = menuTrack_;
    screenX = menuScreenX_;
    screenY = menuScreenY_;
    menuTrack_ = -1;
    return true;
}

void DetachedMixer::render(const UiSnapshot& snapshot, const FontAtlas& font, const IconAtlas& icons,
                           const MixerRenameView& rename) noexcept {
    if (!window_.isOpen()) return;
    static ScissorProcs procs;   // the function pointers are the same in every context
    loadScissor(procs);

    window_.beginFrame(theme::kPaper);
    const int w = window_.drawableWidth();
    const int h = window_.drawableHeight();
    window_.batch().begin();
    widget_.render(window_.batch(), snapshot, font, window_.glyphScratch(),
                   mixerBody(w, h), w, h,
                   procs.enable, procs.disable, procs.scissor, state_.scrollPx,
                   state_.drag == MixerState::Drag::HorizontalScrollbar, &rename);
    if (OsWindow::alwaysOnTopWorks()) {
        BottomPanel::renderOsPin(window_.batch(), icons, BottomPanel::osWindowStripRect(w, h), window_.alwaysOnTop(), w, h);
    }
    window_.batch().flush();
    window_.endFrame();
}

} // namespace aura::ui

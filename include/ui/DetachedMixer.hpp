#pragma once

#include "ui/FontAtlas.hpp"
#include "ui/IconAtlas.hpp"
#include "ui/MixerWidget.hpp"
#include "ui/OsWindow.hpp"
#include "ui/UiSnapshot.hpp"

#include <SDL2/SDL.h>

class AudioEngine;
class Mixer;

namespace aura::ui {

// The MIXER tab in its own OS window. The whole window is the mixer: the same MixerWidget
// update() and render() the docked tab uses, with its own MixerState (scroll, drag).
class DetachedMixer {
public:
    bool open(int x, int y, int width, int height) noexcept;
    void close() noexcept { window_.close(); state_ = MixerState{}; menuTrack_ = -1; pressed_ = false; }

    void placement(int& x, int& y, int& w, int& h) const noexcept { window_.placement(x, y, w, h); }

    [[nodiscard]] bool isOpen() const noexcept { return window_.isOpen(); }
    [[nodiscard]] bool closeRequested() const noexcept { return window_.closeRequested(); }
    bool handleEvent(const SDL_Event& ev) noexcept { return window_.handleEvent(ev); }

    // Once per frame, before the main window draws: faders, pans, M / S, scrolling.
    // inputBlocked: a menu is open, so the window sees no mouse.
    void update(float dtSec, Mixer& mixer, AudioEngine& engine, bool inputBlocked = false) noexcept;
    // A finished fader / pan drag or M / S click in this window, once (see MixerState::Edit).
    bool takeEdit(MixerState::Edit& out) noexcept {
        if (!state_.edit.ready) return false;
        out = state_.edit;
        state_.edit.ready = false;
        return true;
    }
    // A right-click on a strip, once: the track and the SCREEN position of the click.
    bool takeMenuRequest(int& track, int& screenX, int& screenY) noexcept;
    // Once per frame, after the main window's frame was swapped.
    void render(const UiSnapshot& snapshot, const FontAtlas& font, const IconAtlas& icons,
                const MixerRenameView& rename = MixerRenameView{}) noexcept;

    // Renaming in a strip (see MixerState): the strip being edited, a double-click asking for a rename,
    // and a click that should end the edit. Each "take" returns true once.
    void setRenameTrack(int track) noexcept { state_.renameTrack = track; }
    [[nodiscard]] MixerState& mixerState() noexcept { return state_; }
    bool takeRenameRequest(int& track) noexcept {
        if (state_.renameRequest < 0) return false;
        track = state_.renameRequest;
        state_.renameRequest = -1;
        return true;
    }
    bool takeRenameCommit() noexcept {
        const bool c = state_.renameCommit;
        state_.renameCommit = false;
        return c;
    }
    // A mouse button went down in this window last frame (and it did not ask for a menu): a click
    // away from an open menu.
    [[nodiscard]] bool pressedLastFrame() const noexcept { return pressed_; }

    [[nodiscard]] bool hadInput() const noexcept { return window_.hadInput(); }
    void setAlwaysOnTop(bool on) noexcept { window_.setAlwaysOnTop(on); }
    [[nodiscard]] bool alwaysOnTop() const noexcept { return window_.alwaysOnTop(); }
    [[nodiscard]] bool hasKeyboardFocus() const noexcept { return window_.isOpen() && window_.hasKeyboardFocus(); }

private:
    OsWindow window_{};
    MixerState state_{};
    MixerWidget widget_{};
    bool pressed_{false};
    int menuTrack_{-1};
    int menuScreenX_{0};
    int menuScreenY_{0};
};

} // namespace aura::ui

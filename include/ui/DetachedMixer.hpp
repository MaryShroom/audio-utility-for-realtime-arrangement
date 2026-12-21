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
    void close() noexcept { window_.close(); state_ = MixerState{}; }

    void placement(int& x, int& y, int& w, int& h) const noexcept { window_.placement(x, y, w, h); }

    [[nodiscard]] bool isOpen() const noexcept { return window_.isOpen(); }
    [[nodiscard]] bool closeRequested() const noexcept { return window_.closeRequested(); }
    bool handleEvent(const SDL_Event& ev) noexcept { return window_.handleEvent(ev); }

    // Once per frame, before the main window draws: faders, pans, M / S, scrolling.
    void update(float dtSec, Mixer& mixer, AudioEngine& engine) noexcept;
    // Once per frame, after the main window's frame was swapped.
    void render(const UiSnapshot& snapshot, const FontAtlas& font, const IconAtlas& icons) noexcept;

    [[nodiscard]] bool hadInput() const noexcept { return window_.hadInput(); }
    void setAlwaysOnTop(bool on) noexcept { window_.setAlwaysOnTop(on); }
    [[nodiscard]] bool alwaysOnTop() const noexcept { return window_.alwaysOnTop(); }
    [[nodiscard]] bool hasKeyboardFocus() const noexcept { return window_.isOpen() && window_.hasKeyboardFocus(); }

private:
    OsWindow window_{};
    MixerState state_{};
    MixerWidget widget_{};
};

} // namespace aura::ui

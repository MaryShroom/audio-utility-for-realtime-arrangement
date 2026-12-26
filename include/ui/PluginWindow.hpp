#pragma once

#include "ClapHost.hpp"

#include <SDL2/SDL.h>

#include <memory>

namespace aura::ui {

// A plain OS window (no OpenGL) that a CLAP plugin draws into, for plugins that have no floating window of
// their own (Surge XT, other JUCE plugins). X11 only: the plugin gets the window's X11 id.
class PluginWindow final : public ClapEmbedWindow {
public:
    PluginWindow() = default;
    ~PluginWindow() override;
    PluginWindow(const PluginWindow&) = delete;
    PluginWindow& operator=(const PluginWindow&) = delete;

    bool create(const char* title, std::uint32_t width, std::uint32_t height) override;
    [[nodiscard]] unsigned long x11Id() const override { return x11_; }
    void setSize(std::uint32_t width, std::uint32_t height) override;
    void show() override;
    [[nodiscard]] bool closeRequested() const override { return closeRequested_; }

    // For ClapPluginInstance::setEmbedFactory.
    static std::unique_ptr<ClapEmbedWindow> make();
    // The main loop passes the events of other windows here. True: it was one of these windows.
    static bool handleEvent(const SDL_Event& ev) noexcept;

private:
    SDL_Window* window_{nullptr};
    Uint32 id_{0};
    unsigned long x11_{0};
    bool closeRequested_{false};
};

} // namespace aura::ui

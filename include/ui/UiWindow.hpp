#pragma once

#include "ui/Layout2D.hpp"

#include <array>
#include <cstdint>
#include <string>

struct SDL_Window;
union SDL_Event;
using SDL_GLContext = void*;

namespace aura::ui {

struct UiConfig {
    std::string title{"AURA"};
    int width{1280};
    int height{720};
    std::uint32_t targetFps{30};
    bool vsync{true};
    // Where the window opens (a saved place): `hasPlace` false = centred on the default display. `x`, `y` are ignored by
    // compositors that do not let a program place its window (native Wayland).
    bool hasPlace{false};
    int x{0};
    int y{0};
    bool maximized{false};   // open maximized; `width` x `height` is the size it goes back to
};

class UiWindow {
public:
    explicit UiWindow(const UiConfig& cfg);
    ~UiWindow() noexcept;

    UiWindow(const UiWindow&) = delete;
    UiWindow& operator=(const UiWindow&) = delete;

    [[nodiscard]] bool isValid() const noexcept { return window_ != nullptr && glContext_ != nullptr; }
    [[nodiscard]] bool shouldClose() const noexcept { return shouldClose_; }
    // Takes back a close request (the program asked the user first and the answer was to stay).
    void cancelClose() noexcept { shouldClose_ = false; }
    [[nodiscard]] int width() const noexcept { return width_; }
    [[nodiscard]] int height() const noexcept { return height_; }
    [[nodiscard]] int drawableWidth() const noexcept { return drawableWidth_; }
    [[nodiscard]] int drawableHeight() const noexcept { return drawableHeight_; }

    // A point in this window's pixels (drawable) as a screen position. False when SDL cannot tell
    // where the window is (native Wayland).
    [[nodiscard]] bool screenPoint(float px, float py, int& screenX, int& screenY) const noexcept;

    // The display most of this window is on (-1: unknown).
    [[nodiscard]] int displayIndex() const noexcept;

    // The window's place for saving: the rect it has when it is not maximized (kept from the last frame it was normal), and
    // whether it is maximized now. Call refreshPlacement() once a frame first.
    void refreshPlacement() noexcept;
    void placement(int& x, int& y, int& w, int& h, bool& maximized) const noexcept {
        x = normX_; y = normY_; w = normW_; h = normH_; maximized = maximized_;
    }

    // Waits briefly for events when idle; returns false if quitting.
    bool pollEvents(int timeoutMs) noexcept;
    void beginFrame() noexcept;
    void endFrame() noexcept;
    void paceFrame(std::uint64_t frameStartTicksMs) const noexcept;

    // Turn typing on while a text box is being edited. Off by default: key presses and SDL
    // text events only reach MouseInputState::text and the edit keys while it is on.
    void setTextInput(bool on) noexcept;
    [[nodiscard]] bool textInputActive() const noexcept { return textInputOn_; }

    // The computer keyboard plays notes (MouseInputState::pianoKeys): the letter and number keys of the piano
    // (ui/PianoKeys.hpp) are no longer shortcuts (S, U). Ctrl / Alt combinations stay shortcuts. Tab is the sustain
    // pedal (MouseInputState::pianoPedal); its release is always reported, so a pedal never stays down.
    void setPianoKeys(bool on) noexcept;

    // The system clipboard (text only).
    [[nodiscard]] std::string clipboardText() const;
    void setClipboardText(const std::string& text) const noexcept;

    // The text in the window's title bar.
    void setTitle(const std::string& title) const noexcept;

    void setTargetFps(std::uint32_t fps) noexcept { if (fps > 0) targetFps_ = fps; }

    // Events that belong to another OS window (window id, mouse, wheel) are not main-window input:
    // they go to this handler instead. Return value ignored; keys always count as main-window input,
    // so shortcuts work whichever window has the focus.
    using ExtraEventFn = void (*)(const SDL_Event&, void* user);
    void setExtraEventHandler(ExtraEventFn fn, void* user) noexcept { extraEvent_ = fn; extraEventUser_ = user; }

    [[nodiscard]] const MouseInputState& mouseState() const noexcept { return mouse_; }

private:
    void shutdown() noexcept;
    void refreshDrawableSize() noexcept;
    void updateMousePos(int logicalX, int logicalY) noexcept;

    SDL_Window* window_{nullptr};
    SDL_GLContext glContext_{nullptr};
    int normX_{0}, normY_{0}, normW_{0}, normH_{0};   // the rect while the window was last neither maximized nor minimized
    bool maximized_{false};
    int waitMaximized_{0};   // frames to wait for a window opened maximized to say so (until then its size is not its normal one)
    int width_{1280};
    int height_{720};
    int drawableWidth_{1280};
    int drawableHeight_{720};
    std::uint32_t targetFps_{30};
    bool shouldClose_{false};
    bool textInputOn_{false};
    bool pianoKeysOn_{false};
    bool pedalDown_{false};              // the pedal key (Tab) went down and has not come up
    std::array<bool, 29> pianoDown_{};   // piano keys that went down and have not come up (kPianoKeyCount)

    MouseInputState mouse_{};
    ExtraEventFn extraEvent_{nullptr};
    void* extraEventUser_{nullptr};
};

} // namespace aura::ui

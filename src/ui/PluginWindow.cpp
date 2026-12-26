#include "ui/PluginWindow.hpp"

#include <SDL2/SDL_syswm.h>

#include <algorithm>
#include <cstdio>
#include <vector>

namespace aura::ui {

namespace {
std::vector<PluginWindow*>& all() {
    static std::vector<PluginWindow*> windows;   // UI thread only
    return windows;
}
} // namespace

PluginWindow::~PluginWindow() {
    auto& list = all();
    list.erase(std::remove(list.begin(), list.end(), this), list.end());
    if (window_ != nullptr) SDL_DestroyWindow(window_);
}

bool PluginWindow::create(const char* title, std::uint32_t width, std::uint32_t height) {
    window_ = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                               static_cast<int>(width), static_cast<int>(height), SDL_WINDOW_HIDDEN);
    if (window_ == nullptr) return false;
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (SDL_GetWindowWMInfo(window_, &info) != SDL_TRUE || info.subsystem != SDL_SYSWM_X11) {
        std::fprintf(stderr, "AURA: plugin window needs X11 (this session is not running SDL on X11)\n");
        SDL_DestroyWindow(window_);
        window_ = nullptr;
        return false;
    }
    x11_ = static_cast<unsigned long>(info.info.x11.window);
    id_ = SDL_GetWindowID(window_);
    all().push_back(this);
    return true;
}

void PluginWindow::setSize(std::uint32_t width, std::uint32_t height) {
    if (window_ != nullptr) SDL_SetWindowSize(window_, static_cast<int>(width), static_cast<int>(height));
}

void PluginWindow::show() {
    if (window_ != nullptr) SDL_ShowWindow(window_);
}

std::unique_ptr<ClapEmbedWindow> PluginWindow::make() {
    return std::make_unique<PluginWindow>();
}

bool PluginWindow::handleEvent(const SDL_Event& ev) noexcept {
    if (all().empty()) return false;
    Uint32 target = 0;
    switch (ev.type) {
        case SDL_WINDOWEVENT:      target = ev.window.windowID; break;
        case SDL_MOUSEMOTION:      target = ev.motion.windowID; break;
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP:    target = ev.button.windowID; break;
        case SDL_MOUSEWHEEL:       target = ev.wheel.windowID; break;
        default: return false;
    }
    for (PluginWindow* w : all()) {
        if (w->id_ != target) continue;
        if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_CLOSE) w->closeRequested_ = true;
        return true;
    }
    return false;
}

} // namespace aura::ui

#pragma once

#include <filesystem>

namespace aura::ui {

// User preferences for the app window, kept between runs.
struct AppSettings {
    int maxFps{60};
    int idleWaitMs{33};   // how long the loop waits for input when nothing is moving

    // Panel layout, restored on the next start. Sizes are in pixels, 0 = automatic.
    int leftWidth{0};
    int rightWidth{0};
    int bottomHeight{0};
    bool leftCollapsed{false};
    bool rightCollapsed{false};
    bool bottomCollapsed{false};
    int bottomTab{0};     // 0 = mixer, 1 = piano roll
    int snapIndex{1};     // piano roll snap: 0 = 1/4, 1 = 1/8, 2 = 1/16
    int timelineZoom{20}; // timeline zoom, in pixels per beat

    bool operator==(const AppSettings&) const = default;

    // $XDG_CONFIG_HOME/aura/settings.conf, else ~/.config/aura/settings.conf.
    // Empty when neither variable is set.
    [[nodiscard]] static std::filesystem::path defaultPath();

    // A missing file or a bad line keeps the default for that value.
    [[nodiscard]] static AppSettings load(const std::filesystem::path& path);

    // Returns false when the file could not be written.
    bool save(const std::filesystem::path& path) const;
};

} // namespace aura::ui

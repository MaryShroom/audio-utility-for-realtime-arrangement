#pragma once

#include <filesystem>

namespace aura::ui {

// User preferences for the app window, kept between runs.
struct AppSettings {
    int maxFps{60};
    int idleWaitMs{33};   // how long the loop waits for input when nothing is moving

    // $XDG_CONFIG_HOME/aura/settings.conf, else ~/.config/aura/settings.conf.
    // Empty when neither variable is set.
    [[nodiscard]] static std::filesystem::path defaultPath();

    // A missing file or a bad line keeps the default for that value.
    [[nodiscard]] static AppSettings load(const std::filesystem::path& path);

    // Returns false when the file could not be written.
    bool save(const std::filesystem::path& path) const;
};

} // namespace aura::ui

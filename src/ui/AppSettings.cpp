#include "ui/AppSettings.hpp"

#include <charconv>
#include <cstdlib>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>

namespace aura::ui {

std::filesystem::path AppSettings::defaultPath() {
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    if (xdg != nullptr && xdg[0] != '\0') {
        return std::filesystem::path(xdg) / "aura" / "settings.conf";
    }
    const char* home = std::getenv("HOME");
    if (home != nullptr && home[0] != '\0') {
        return std::filesystem::path(home) / ".config" / "aura" / "settings.conf";
    }
    return {};
}

AppSettings AppSettings::load(const std::filesystem::path& path) {
    AppSettings out{};
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line)) {
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos) continue;

        const std::string_view key(line.data(), eq);
        int value = 0;
        const char* first = line.data() + eq + 1;
        const char* last = line.data() + line.size();
        if (std::from_chars(first, last, value).ec != std::errc{}) continue;

        // The ranges stop a hand-edited file from freezing or spinning the UI.
        if (key == "max_fps" && value >= 15 && value <= 240) out.maxFps = value;
        if (key == "idle_wait_ms" && value >= 1 && value <= 250) out.idleWaitMs = value;
    }
    return out;
}

bool AppSettings::save(const std::filesystem::path& path) const {
    if (path.empty()) return false;
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec) return false;

    std::ofstream out(path, std::ios::trunc);
    out << "max_fps=" << maxFps << '\n'
        << "idle_wait_ms=" << idleWaitMs << '\n';
    return static_cast<bool>(out.flush());
}

} // namespace aura::ui

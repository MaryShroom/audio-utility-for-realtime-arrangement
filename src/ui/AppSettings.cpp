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

namespace {
const char* const kFloatNames[AppSettings::kFloatSlots] = {"mixer", "roll", "left", "right", "osmixer", "osroll"};
}

// A new saved setting needs a line here and in save(), or it is lost on restart.
AppSettings AppSettings::load(const std::filesystem::path& path) {
    AppSettings out{};
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line)) {
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos) continue;

        const std::string_view key(line.data(), eq);
        if (key == "clap_path") {   // the only setting that is text: a folder, one per line
            const std::string folder = line.substr(eq + 1);
            if (!folder.empty() && out.clapFolders.size() < 32) out.clapFolders.push_back(folder);
            continue;
        }
        if (key == "midi_controller") {   // text too: one controller per line
            const std::string name = line.substr(eq + 1);
            if (!name.empty() && out.midiControllers.size() < 32) out.midiControllers.push_back(name);
            continue;
        }
        if (key == "capture_device") {   // text too: an ALSA device name
            const std::string dev = line.substr(eq + 1);
            if (!dev.empty() && dev.size() < 128) out.captureDevice = dev;
            continue;
        }
        int value = 0;
        const char* first = line.data() + eq + 1;
        const char* last = line.data() + line.size();
        if (std::from_chars(first, last, value).ec != std::errc{}) continue;

        // The ranges stop a hand-edited file from freezing or spinning the UI.
        const auto take = [&](const char* name, int lo, int hi, int& dst) {
            if (key == name && value >= lo && value <= hi) dst = value;
        };
        take("max_fps", 15, 240, out.maxFps);
        take("idle_wait_ms", 1, 250, out.idleWaitMs);
        take("left_width", 0, 4000, out.leftWidth);
        take("right_width", 0, 4000, out.rightWidth);
        take("bottom_height", 0, 4000, out.bottomHeight);
        take("bottom_tab", 0, 2, out.bottomTab);
        take("snap", 0, 2, out.snapIndex);
        take("timeline_zoom", 4, 160, out.timelineZoom);
        take("timeline_snap", 0, 4, out.timelineSnap);
        take("theme", 0, 2, out.theme);
        take("record_offset_ms", -1, 500, out.recordOffsetMs);
        take("count_in_bars", 0, 2, out.countInBars);
        const auto takeFlag = [&](const char* name, bool& dst) {
            if (key == name && (value == 0 || value == 1)) dst = (value == 1);
        };
        takeFlag("left_collapsed", out.leftCollapsed);
        takeFlag("right_collapsed", out.rightCollapsed);
        takeFlag("bottom_collapsed", out.bottomCollapsed);
        takeFlag("timeline_follow", out.timelineFollow);
        takeFlag("menus_own_window", out.menusOwnWindow);
        takeFlag("click_follows_sound", out.clickFollowsSound);
        takeFlag("monitor_input", out.monitorInput);
        for (int i = 0; i < kFloatSlots; ++i) {
            const std::string base = std::string("float_") + kFloatNames[i];
            const std::string k(key);
            FloatPlace& f = out.floats[i];
            if (k == base) { if (value == 0 || value == 1) f.floating = (value == 1); }
            else if (k == base + "_x") { if (value >= -20000 && value <= 20000) f.x = value; }
            else if (k == base + "_y") { if (value >= -20000 && value <= 20000) f.y = value; }
            else if (k == base + "_w") { if (value >= 0 && value <= 20000) f.w = value; }
            else if (k == base + "_h") { if (value >= 0 && value <= 20000) f.h = value; }
            else if (k == base + "_pin") { if (value == 0 || value == 1) f.pinned = (value == 1); }
        }
    }
    return out;
}

bool AppSettings::save(const std::filesystem::path& path) const {
    if (path.empty()) return false;
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec) return false;

    // Write beside the real file and rename over it, so a failed write keeps the old settings.
    const std::filesystem::path tmp = path.string() + ".tmp";
    std::ofstream out(tmp, std::ios::trunc);
    out << "max_fps=" << maxFps << '\n'
        << "idle_wait_ms=" << idleWaitMs << '\n'
        << "left_width=" << leftWidth << '\n'
        << "right_width=" << rightWidth << '\n'
        << "bottom_height=" << bottomHeight << '\n'
        << "left_collapsed=" << (leftCollapsed ? 1 : 0) << '\n'
        << "right_collapsed=" << (rightCollapsed ? 1 : 0) << '\n'
        << "bottom_collapsed=" << (bottomCollapsed ? 1 : 0) << '\n'
        << "bottom_tab=" << bottomTab << '\n'
        << "snap=" << snapIndex << '\n'
        << "timeline_zoom=" << timelineZoom << '\n'
        << "timeline_snap=" << timelineSnap << '\n'
        << "timeline_follow=" << (timelineFollow ? 1 : 0) << '\n'
        << "menus_own_window=" << (menusOwnWindow ? 1 : 0) << '\n'
        << "click_follows_sound=" << (clickFollowsSound ? 1 : 0) << '\n'
        << "record_offset_ms=" << recordOffsetMs << '\n'
        << "monitor_input=" << (monitorInput ? 1 : 0) << '\n'
        << "count_in_bars=" << countInBars << '\n'
        << "capture_device=" << captureDevice << '\n'
        << "theme=" << theme << '\n';
    for (const std::string& folder : clapFolders) out << "clap_path=" << folder << '\n';
    for (const std::string& name : midiControllers) out << "midi_controller=" << name << '\n';
    for (int i = 0; i < kFloatSlots; ++i) {
        const std::string base = std::string("float_") + kFloatNames[i];
        const FloatPlace& f = floats[i];
        out << base << '=' << (f.floating ? 1 : 0) << '\n'
            << base << "_x=" << f.x << '\n'
            << base << "_y=" << f.y << '\n'
            << base << "_w=" << f.w << '\n'
            << base << "_h=" << f.h << '\n'
            << base << "_pin=" << (f.pinned ? 1 : 0) << '\n';
    }
    out.close();   // flushes: a full disk often shows only here
    if (!out) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    std::filesystem::rename(tmp, path, ec);
    return !ec;
}

} // namespace aura::ui

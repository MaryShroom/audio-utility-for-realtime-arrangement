#pragma once

#include <filesystem>
#include <string>
#include <vector>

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
    int bottomTab{0};     // 0 = mixer, 1 = piano roll, 2 = FX
    int snapIndex{1};     // piano roll snap: 0 = 1/4, 1 = 1/8, 2 = 1/16
    int timelineZoom{20}; // timeline zoom, in pixels per beat
    int timelineSnap{4};  // timeline snap: 0 = off, 1 = bar, 2 = 1/4, 3 = 1/8, 4 = 1/16
    bool timelineFollow{false};   // scroll along with the playhead
    bool clickFollowsSound{true}; // metronome delayed like the mix (plugin delay compensation); off: click on the playhead
    bool menusOwnWindow{false};   // right-click menus open as their own borderless window
    int theme{0};                 // 0 = Paper, 1 = Dark, 2 = Blueprint
    std::vector<std::string> clapFolders;   // extra folders to look for .clap plugins in (clap_path= lines)
    int recordInput{0};           // audio recording: 0 = both input channels, 1 = left only, 2 = right only
    bool monitorInput{false};     // hear the input while recording (use headphones: a microphone and speakers howl)
    int countInBars{0};           // Record from a stopped transport: bars of clicks first (0 = none, 1, 2)
    std::string captureDevice{"default"};   // ALSA input device for recording (capture_device= line)
    // MIDI controllers to connect (midi_controller= lines): "<client name>: <port name>", as MidiSource::name.
    std::vector<std::string> midiControllers;
    // The controllers found right now (filled by the app every moment, shown in the settings box). Not saved, and
    // ignored when two settings are compared.
    struct Found {
        std::vector<std::string> names;
        bool operator==(const Found&) const { return true; }
    } midiFound;
    bool midiAvailable{true};     // not saved: false when the system has no MIDI sequencer
    int recordOffsetMs{-1};       // how much earlier a take is placed to cancel the sound's round trip; -1 = estimate from the buffers

    // Floating panels: whether each one is out of its dock, and where it sits (pixels, w == 0: not
    // placed yet). The window keeps a restored panel inside the window.
    struct FloatPlace {
        bool floating{false};
        int x{0}, y{0}, w{0}, h{0};
        bool pinned{false};   // OS windows: kept above the main window
        bool operator==(const FloatPlace&) const = default;
    };
    enum FloatSlot { kFloatMixer = 0, kFloatRoll = 1, kFloatLeft = 2, kFloatRight = 3,
                     kOsMixer = 4,   // the mixer's OS window: floating = it was open; x, y, w, h = its screen rect
                     kOsRoll = 5,    // the piano roll's OS window, same meaning
                     kFloatSlots = 6 };
    FloatPlace floats[kFloatSlots]{};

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

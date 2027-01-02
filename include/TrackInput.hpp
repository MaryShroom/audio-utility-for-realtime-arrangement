#pragma once

#include <algorithm>
#include <string>
#include <string_view>

// Where a track takes its recording from. Set in the inspector's TRACK tab, saved with the project.
// UI thread only (the audio thread never looks at it).
struct TrackInput {
    // The computer keyboard as a MIDI source (a controller's name never starts with '@').
    static constexpr std::string_view kKeyboard = "@keyboard";

    int audio{0};            // audio track: 0 = both input channels, 1 = left only, 2 = right only (RecordInput)
    bool monitor{false};     // audio track: hear this track's input through the speakers while a take runs (headphones:
                             // a microphone near speakers howls)
    int recordOffsetMs{-1};  // audio track: how much earlier its take is placed to cancel the sound's round trip;
                             // -1 = the app's value (record_offset_ms= in settings.conf, else an estimate from the buffers)
    std::string audioDevice; // audio track: the ALSA capture device to record from ("" = the app's own choice, the
                             // capture_device= line of settings.conf); a name from AudioDevices.hpp
    std::string midiSource;  // MIDI track: "" = every controller and the computer keyboard, kKeyboard = the computer
                             // keyboard only, otherwise one controller by name (as MidiPorts lists it)
    int midiChannel{0};      // MIDI track: 0 = every MIDI channel, 1..16 = that channel only

    bool operator==(const TrackInput&) const = default;

    // Puts a value read from a file in range.
    [[nodiscard]] TrackInput sanitized() const {
        TrackInput t = *this;
        t.audio = std::clamp(t.audio, 0, 2);
        t.midiChannel = std::clamp(t.midiChannel, 0, 16);
        t.recordOffsetMs = std::clamp(t.recordOffsetMs, -1, 500);
        if (t.midiSource.size() > 200) t.midiSource.clear();
        if (t.audioDevice.size() > 200) t.audioDevice.clear();
        return t;
    }

    // Does this MIDI track take a note from `source` (a controller's name, or kKeyboard) on `channel` (0..15; -1 for
    // the computer keyboard, which has none)?
    [[nodiscard]] bool acceptsMidi(std::string_view source, int channel) const noexcept {
        if (!midiSource.empty() && midiSource != source) return false;
        if (midiChannel != 0 && channel >= 0 && channel + 1 != midiChannel) return false;
        return true;
    }
};

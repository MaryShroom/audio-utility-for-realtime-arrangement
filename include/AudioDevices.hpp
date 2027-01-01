#pragma once

#include <string>
#include <vector>

// The audio inputs (ALSA capture devices) a track can record from. Which sound server sits behind them depends on the
// distro: "pulse" and "pipewire" are the sound server's own input (which microphone or app it is wired to is set there,
// in pavucontrol, qpwgraph, EasyEffects ...), "sysdefault:CARD=x" is one sound card directly.
struct AudioInputDevice {
    std::string name;    // what snd_pcm_open takes, e.g. "pipewire" or "sysdefault:CARD=PCH"
    std::string label;   // what the button shows, e.g. "PipeWire Sound Server"
};

// One entry of ALSA's device name hints, as it comes (ioid: "Input", "Output" or empty = both).
struct AudioDeviceHint {
    std::string name;
    std::string desc;
    std::string ioid;
};

// Keeps the hints that make a sensible input list: default, pulse, pipewire, jack and every sound card's
// sysdefault; no output-only entries, no duplicates, no raw hw: / surround / hdmi / plugin variants. In the order
// default, the sound servers, the cards. Pure (no ALSA call), so it can be tested.
[[nodiscard]] std::vector<AudioInputDevice> pickAudioInputs(const std::vector<AudioDeviceHint>& hints);

// Asks ALSA for the devices (UI thread; it can take a moment, so call it at startup and when the user opens the list,
// not every frame). Empty when ALSA gives nothing.
[[nodiscard]] std::vector<AudioInputDevice> listAudioInputs();

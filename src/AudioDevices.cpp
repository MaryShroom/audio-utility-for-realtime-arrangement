#include "AudioDevices.hpp"

#include <alsa/asoundlib.h>

#include <algorithm>
#include <cstdlib>
#include <string_view>

namespace {

// 0 = not wanted, 1 = default, 2 = a sound server, 3 = a card
int rankOf(std::string_view name) {
    if (name == "default") return 1;
    if (name == "pulse" || name == "pipewire") return 2;   // ("jack" is left out: it only works with a JACK server running, and opening it prints errors)
    if (name.substr(0, 11) == "sysdefault:") return 3;
    return 0;
}

std::string firstLine(const std::string& s) {
    const std::size_t nl = s.find('\n');
    return nl == std::string::npos ? s : s.substr(0, nl);
}

}  // namespace

std::vector<AudioInputDevice> pickAudioInputs(const std::vector<AudioDeviceHint>& hints) {
    std::vector<std::pair<int, AudioInputDevice>> ranked;
    for (const AudioDeviceHint& h : hints) {
        if (h.ioid == "Output") continue;
        const int rank = rankOf(h.name);
        if (rank == 0) continue;
        const bool seen = std::any_of(ranked.begin(), ranked.end(), [&](const auto& r) { return r.second.name == h.name; });
        if (seen) continue;
        std::string label = firstLine(h.desc);
        if (label.empty()) label = h.name;
        if (h.name == "default") label = "System default";   // (ALSA calls it "Default ALSA Output", which is about playback)
        if (label.size() > 120) label.resize(120);
        ranked.push_back({rank, AudioInputDevice{h.name, std::move(label)}});
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<AudioInputDevice> out;
    out.reserve(ranked.size());
    for (auto& r : ranked) out.push_back(std::move(r.second));
    return out;
}

std::vector<AudioInputDevice> listAudioInputs() {
    std::vector<AudioDeviceHint> hints;
    void** list = nullptr;
    if (snd_device_name_hint(-1, "pcm", &list) != 0 || list == nullptr) return {};
    for (void** p = list; *p != nullptr; ++p) {
        AudioDeviceHint h;
        const auto grab = [&](const char* key) {
            char* text = snd_device_name_get_hint(*p, key);
            std::string s = text != nullptr ? text : "";
            std::free(text);
            return s;
        };
        h.name = grab("NAME");
        h.desc = grab("DESC");
        h.ioid = grab("IOID");
        hints.push_back(std::move(h));
    }
    snd_device_name_free_hint(list);
    return pickAudioInputs(hints);
}

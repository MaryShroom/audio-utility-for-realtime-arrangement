#pragma once

#include <alsa/asoundlib.h>

#include <string>
#include <vector>

// A MIDI controller as the system shows it: an ALSA sequencer port that sends MIDI.
struct MidiSource {
    int client{0};
    int port{0};
    std::string name;   // "<client name>: <port name>", the same after a reboot (the numbers are not)
};

// Finds the controllers and connects them to our input port (MidiInput). Any number can be connected at once; their
// notes arrive in the same queue. Uses a sequencer client of its own, because a client's handle must not be used from two
// threads and MidiInput's handle is busy waiting for events. UI thread only.
class MidiPorts {
public:
    MidiPorts() = default;
    ~MidiPorts() { close(); }
    MidiPorts(const MidiPorts&) = delete;
    MidiPorts& operator=(const MidiPorts&) = delete;

    // `destClient` / `destPort`: our input port (MidiInput::clientId() / portId()).
    bool open(int destClient, int destPort);
    void close() noexcept;
    [[nodiscard]] bool isOpen() const noexcept { return seq_ != nullptr; }

    // Every port that can send MIDI, except our own and the system's (timer, announce, "Midi Through").
    [[nodiscard]] std::vector<MidiSource> list() const;
    [[nodiscard]] bool isConnected(const MidiSource& source) const;
    // Connecting twice is fine (true). False: the port is gone or refused.
    bool connect(const MidiSource& source);
    bool disconnect(const MidiSource& source);

private:
    snd_seq_t* seq_{nullptr};
    int ownClient_{-1};
    int destClient_{-1};
    int destPort_{-1};
};

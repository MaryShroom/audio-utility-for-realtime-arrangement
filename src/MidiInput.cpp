#include "MidiInput.hpp"

#include <poll.h>
#include <algorithm>
#include <utility>
#include <vector>

MidiInput::~MidiInput() {
    close();
}

bool MidiInput::open(
    const std::string& clientName,
    const std::string& portName,
    const std::string& connectSource
) {
    close();

    if (snd_seq_open(&seq_, "default", SND_SEQ_OPEN_INPUT, SND_SEQ_NONBLOCK) < 0) {
        seq_ = nullptr;
        return false;
    }

    snd_seq_set_client_name(seq_, clientName.c_str());

    portId_ = snd_seq_create_simple_port(
        seq_,
        portName.c_str(),
        SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE,
        SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION
    );

    if (portId_ < 0) {
        snd_seq_close(seq_);
        seq_ = nullptr;
        return false;
    }

    if (!connectSource.empty()) {
        snd_seq_addr_t sender{};
        if (snd_seq_parse_address(seq_, &sender, connectSource.c_str()) >= 0) {
            snd_seq_connect_from(seq_, portId_, sender.client, sender.port);
        }
    }

    queue_.clear();
    running_.store(true, std::memory_order_release);
    pollThread_ = std::thread(&MidiInput::pollLoop, this);
    return true;
}

void MidiInput::close() noexcept {
    running_.store(false, std::memory_order_release);

    if (pollThread_.joinable() && pollThread_.get_id() != std::this_thread::get_id())
        pollThread_.join();

    if (seq_ != nullptr) {
        snd_seq_close(seq_);
        seq_ = nullptr;
    }
    portId_ = -1;
}

void MidiInput::pollLoop() {
    const int npfds = snd_seq_poll_descriptors_count(seq_, POLLIN);
    if (npfds <= 0) {
        return;
    }

    std::vector<pollfd> pfds(static_cast<std::size_t>(npfds));

    while (running_.load(std::memory_order_acquire)) {
        const int count = snd_seq_poll_descriptors(seq_, pfds.data(), static_cast<unsigned int>(npfds), POLLIN);
        if (count <= 0) break;

        const int ready = ::poll(pfds.data(), static_cast<unsigned int>(count), 25);
        if (ready <= 0) continue;

        bool any = false;
        while (running_.load(std::memory_order_acquire)) {
            snd_seq_event_t* ev = nullptr;
            const int err = snd_seq_event_input(seq_, &ev);
            if (err < 0 || ev == nullptr) break; // -EAGAIN when no more events currently queued

            handleSeqEvent(ev);
            any = true;
        }
        if (any && wake_) wake_();
    }
}

void MidiInput::handleSeqEvent(const snd_seq_event_t* ev) noexcept {
    if (ev == nullptr) return;

    switch (ev->type) {
        case SND_SEQ_EVENT_NOTEON: {
            const auto vel = static_cast<std::uint8_t>(ev->data.note.velocity & 0x7Fu);
            const auto note = static_cast<std::uint8_t>(ev->data.note.note & 0x7Fu);
            const auto ch = static_cast<std::uint8_t>(ev->data.note.channel & 0x0Fu);
            queue_.push(MidiEvent{
                .type = (vel == 0) ? MidiEventType::NoteOff : MidiEventType::NoteOn,
                .channel = ch,
                .data1 = note,
                .data2 = vel,
                .sampleOffset = 0,
                .source = static_cast<std::uint16_t>((ev->source.client << 8) | ev->source.port)
            });
            break;
        }
        case SND_SEQ_EVENT_NOTEOFF: {
            const auto vel = static_cast<std::uint8_t>(ev->data.note.velocity & 0x7Fu);
            const auto note = static_cast<std::uint8_t>(ev->data.note.note & 0x7Fu);
            const auto ch = static_cast<std::uint8_t>(ev->data.note.channel & 0x0Fu);
            queue_.push(MidiEvent{
                .type = MidiEventType::NoteOff,
                .channel = ch,
                .data1 = note,
                .data2 = vel,
                .sampleOffset = 0,
                .source = static_cast<std::uint16_t>((ev->source.client << 8) | ev->source.port)
            });
            break;
        }
        case SND_SEQ_EVENT_CONTROLLER: {
            const auto ch = static_cast<std::uint8_t>(ev->data.control.channel & 0x0Fu);
            const auto cc = static_cast<std::uint8_t>(ev->data.control.param & 0x7Fu);
            const auto val = static_cast<std::uint8_t>(ev->data.control.value & 0x7Fu);
            queue_.push(MidiEvent{
                .type = MidiEventType::ControlChange,
                .channel = ch,
                .data1 = cc,
                .data2 = val,
                .sampleOffset = 0,
                .source = static_cast<std::uint16_t>((ev->source.client << 8) | ev->source.port)
            });
            break;
        }
        case SND_SEQ_EVENT_PITCHBEND: {   // ALSA: -8192..8191; as a 14-bit value 0..16383
            const int v = std::clamp(static_cast<int>(ev->data.control.value), -8192, 8191) + 8192;
            queue_.push(MidiEvent{
                .type = MidiEventType::PitchBend,
                .channel = static_cast<std::uint8_t>(ev->data.control.channel & 0x0Fu),
                .data1 = static_cast<std::uint8_t>(v & 0x7F),
                .data2 = static_cast<std::uint8_t>((v >> 7) & 0x7F),
                .sampleOffset = 0,
                .source = static_cast<std::uint16_t>((ev->source.client << 8) | ev->source.port)
            });
            break;
        }
        default:
            break;
    }
}

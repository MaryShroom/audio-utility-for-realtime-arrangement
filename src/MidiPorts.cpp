#include "MidiPorts.hpp"

#include <cerrno>
#include <cstring>

bool MidiPorts::open(int destClient, int destPort) {
    close();
    if (snd_seq_open(&seq_, "default", SND_SEQ_OPEN_DUPLEX, 0) < 0) {
        seq_ = nullptr;
        return false;
    }
    snd_seq_set_client_name(seq_, "AURA MIDI connections");
    ownClient_ = snd_seq_client_id(seq_);
    destClient_ = destClient;
    destPort_ = destPort;
    return true;
}

void MidiPorts::close() noexcept {
    if (seq_ != nullptr) {
        snd_seq_close(seq_);
        seq_ = nullptr;
    }
}

std::vector<MidiSource> MidiPorts::list() const {
    std::vector<MidiSource> out;
    if (seq_ == nullptr) return out;

    snd_seq_client_info_t* client = nullptr;
    snd_seq_port_info_t* port = nullptr;
    if (snd_seq_client_info_malloc(&client) < 0) return out;
    if (snd_seq_port_info_malloc(&port) < 0) {
        snd_seq_client_info_free(client);
        return out;
    }

    snd_seq_client_info_set_client(client, -1);
    while (snd_seq_query_next_client(seq_, client) >= 0) {
        const int c = snd_seq_client_info_get_client(client);
        const char* clientName = snd_seq_client_info_get_name(client);
        if (c == 0 || c == ownClient_ || c == destClient_) continue;   // System, and ourselves
        if (clientName != nullptr && std::strcmp(clientName, "Midi Through") == 0) continue;

        snd_seq_port_info_set_client(port, c);
        snd_seq_port_info_set_port(port, -1);
        while (snd_seq_query_next_port(seq_, port) >= 0) {
            const unsigned int caps = snd_seq_port_info_get_capability(port);
            const unsigned int need = SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ;
            if ((caps & need) != need || (caps & SND_SEQ_PORT_CAP_NO_EXPORT) != 0) continue;
            const char* portName = snd_seq_port_info_get_name(port);
            MidiSource s;
            s.client = c;
            s.port = snd_seq_port_info_get_port(port);
            s.name = std::string(clientName != nullptr ? clientName : "?") + ": " + (portName != nullptr ? portName : "?");
            out.push_back(std::move(s));
        }
    }
    snd_seq_port_info_free(port);
    snd_seq_client_info_free(client);
    return out;
}

namespace {
// The subscription "source -> our port", for the calls below.
bool withSubscription(snd_seq_t* seq, const MidiSource& source, int destClient, int destPort, int (*call)(snd_seq_t*, snd_seq_port_subscribe_t*)) {
    snd_seq_port_subscribe_t* sub = nullptr;
    if (snd_seq_port_subscribe_malloc(&sub) < 0) return false;
    snd_seq_addr_t sender{};
    sender.client = static_cast<unsigned char>(source.client);
    sender.port = static_cast<unsigned char>(source.port);
    snd_seq_addr_t dest{};
    dest.client = static_cast<unsigned char>(destClient);
    dest.port = static_cast<unsigned char>(destPort);
    snd_seq_port_subscribe_set_sender(sub, &sender);
    snd_seq_port_subscribe_set_dest(sub, &dest);
    const int r = call(seq, sub);
    snd_seq_port_subscribe_free(sub);
    return r >= 0 || r == -EBUSY;   // (-EBUSY: already connected)
}
}  // namespace

bool MidiPorts::isConnected(const MidiSource& source) const {
    if (seq_ == nullptr) return false;
    snd_seq_port_subscribe_t* sub = nullptr;
    if (snd_seq_port_subscribe_malloc(&sub) < 0) return false;
    snd_seq_addr_t sender{};
    sender.client = static_cast<unsigned char>(source.client);
    sender.port = static_cast<unsigned char>(source.port);
    snd_seq_addr_t dest{};
    dest.client = static_cast<unsigned char>(destClient_);
    dest.port = static_cast<unsigned char>(destPort_);
    snd_seq_port_subscribe_set_sender(sub, &sender);
    snd_seq_port_subscribe_set_dest(sub, &dest);
    const bool yes = snd_seq_get_port_subscription(seq_, sub) == 0;
    snd_seq_port_subscribe_free(sub);
    return yes;
}

bool MidiPorts::connect(const MidiSource& source) {
    return seq_ != nullptr && withSubscription(seq_, source, destClient_, destPort_, &snd_seq_subscribe_port);
}

bool MidiPorts::disconnect(const MidiSource& source) {
    if (seq_ == nullptr) return false;
    return withSubscription(seq_, source, destClient_, destPort_, &snd_seq_unsubscribe_port);
}

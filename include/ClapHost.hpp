#pragma once

#include "Transport.hpp"
#include "MidiInput.hpp"

#include <clap/clap.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

struct ClapPluginInfo {
    std::string id;
    std::string name;
    std::string version;
    std::string vendor;
};

class ClapPluginInstance {
public:
    static constexpr std::size_t kMaxBlockNoteEvents = 256;

    ClapPluginInstance(
        void* dlHandle,
        const clap_plugin_entry_t* entry,
        const clap_plugin_factory_t* factory,
        const std::string& pluginId,
        const std::string& hostName = "AURA",
        const std::string& hostVersion = "0.1.0"
    );
    ~ClapPluginInstance() noexcept;

    ClapPluginInstance(const ClapPluginInstance&) = delete;
    ClapPluginInstance& operator=(const ClapPluginInstance&) = delete;
    ClapPluginInstance(ClapPluginInstance&& other) noexcept;
    ClapPluginInstance& operator=(ClapPluginInstance&& other) noexcept;

    [[nodiscard]] bool isValid() const noexcept { return plugin_ != nullptr; }
    [[nodiscard]] bool isActive() const noexcept { return active_; }
    [[nodiscard]] bool isProcessing() const noexcept { return processing_; }
    [[nodiscard]] const std::string& lastError() const noexcept { return lastError_; }

    // Main-thread lifecycle
    bool activate(double sampleRate, std::uint32_t minFrames, std::uint32_t maxFrames) noexcept;
    void deactivate() noexcept;
    bool startProcessing() noexcept;
    void stopProcessing() noexcept;

    // Queries CLAP_EXT_LATENCY if exposed by the plugin
    [[nodiscard]] std::uint32_t getReportedLatencySamples() const noexcept;

    // Zero-allocation audio-thread processing for stereo buffers with optional MIDI & Transport.
    // Callers should ensure left.size() == right.size() <= maxFrames passed to activate().
    bool processStereo(
        std::span<float> left,
        std::span<float> right,
        std::int64_t steadyTimeSamples = 0,
        std::span<const MidiEvent> midiEvents = {},
        const Transport* transport = nullptr,
        std::size_t transportBlockStartFrame = 0
    ) noexcept;

private:
    void release() noexcept;

    static std::uint32_t inEventsSize(const clap_input_events_t* list) noexcept;
    static const clap_event_header_t* inEventsGet(
        const clap_input_events_t* list,
        std::uint32_t index
    ) noexcept;
    static bool outEventsTryPush(
        const clap_output_events_t* list,
        const clap_event_header_t* event
    ) noexcept;

    static const void* hostGetExtension(const clap_host_t* host, const char* extensionId) noexcept;
    static void hostRequestRestart(const clap_host_t* host) noexcept;
    static void hostRequestProcess(const clap_host_t* host) noexcept;
    static void hostRequestCallback(const clap_host_t* host) noexcept;

    void* dlHandle_{nullptr};
    const clap_plugin_entry_t* entry_{nullptr};
    const clap_plugin_factory_t* factory_{nullptr};
    const clap_plugin_t* plugin_{nullptr};
    const clap_plugin_latency_t* latencyExt_{nullptr};

    std::string hostName_;
    std::string hostVersion_;
    clap_host_t host_{};

    double sampleRate_{48000.0};
    bool active_{false};
    bool processing_{false};
    std::string lastError_;

    // Preallocated audio-thread buffer & event descriptors (zero heap allocations in processStereo)
    std::array<float*, 2> inputChannelPtrs_{{nullptr, nullptr}};
    std::array<float*, 2> outputChannelPtrs_{{nullptr, nullptr}};
    clap_audio_buffer_t inputBuffer_{};
    clap_audio_buffer_t outputBuffer_{};
    clap_event_transport_t transportEvent_{};
    std::array<clap_event_note_t, kMaxBlockNoteEvents> blockNoteEvents_{};
    std::uint32_t blockNoteEventCount_{0};
    clap_input_events_t inEvents_{};
    clap_output_events_t outEvents_{};
};

class ClapLibrary {
public:
    ClapLibrary() = default;
    explicit ClapLibrary(const std::string& path);
    ~ClapLibrary() noexcept;

    ClapLibrary(const ClapLibrary&) = delete;
    ClapLibrary& operator=(const ClapLibrary&) = delete;
    ClapLibrary(ClapLibrary&& other) noexcept;
    ClapLibrary& operator=(ClapLibrary&& other) noexcept;

    bool open(const std::string& path);
    void close() noexcept;

    [[nodiscard]] bool isOpen() const noexcept { return handle_ != nullptr && entry_ != nullptr; }
    [[nodiscard]] const std::string& path() const noexcept { return path_; }
    [[nodiscard]] const std::string& lastError() const noexcept { return lastError_; }

    [[nodiscard]] std::vector<ClapPluginInfo> listPlugins() const;
    [[nodiscard]] ClapPluginInstance createInstance(const std::string& pluginId);

private:
    void releaseHandleOnly() noexcept;

    std::string path_;
    void* handle_{nullptr};
    const clap_plugin_entry_t* entry_{nullptr};
    const clap_plugin_factory_t* factory_{nullptr};
    std::string lastError_;
};

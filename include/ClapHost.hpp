#pragma once

#include "Transport.hpp"
#include "MidiInput.hpp"
#include "AutomationLane.hpp"

#include <clap/clap.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>
#include <algorithm>

struct ClapPluginInfo {
    std::string id;
    std::string name;
    std::string version;
    std::string vendor;
    bool audioEffect{false};   // its features include "audio-effect"
};

struct ClapParamEvent {
    clap_id paramId{CLAP_INVALID_ID};
    double value{0.0};
    std::uint32_t sampleOffset{0};
    void* cookie{nullptr};
};

[[nodiscard]] inline std::size_t appendAutomationToClapParams(
    const AutomationLane& lane,
    std::size_t startFrame,
    std::size_t numFrames,
    clap_id paramId,
    std::span<ClapParamEvent> outEvents,
    void* cookie = nullptr
) noexcept {
    if (numFrames == 0 || outEvents.empty()) {
        return 0;
    }

    const std::size_t maxCount = std::min(numFrames, outEvents.size());
    std::size_t written = 0;

    // Emit initial value at block start (sampleOffset = 0)
    outEvents[written++] = ClapParamEvent{
        .paramId = paramId,
        .value = static_cast<double>(lane.valueAtFrame(startFrame)),
        .sampleOffset = 0u,
        .cookie = cookie
    };

    if (lane.points().empty() || written >= maxCount) {
        return written;
    }

    const std::size_t endFrame = startFrame + numFrames;
    for (const AutomationPoint& pt : lane.points()) {
        if (written >= maxCount) break;
        if (pt.frame <= startFrame) {
            continue;
        }
        if (pt.frame >= endFrame) {
            break;
        }
        outEvents[written++] = ClapParamEvent{
            .paramId = paramId,
            .value = static_cast<double>(pt.value),
            .sampleOffset = static_cast<std::uint32_t>(pt.frame - startFrame),
            .cookie = cookie
        };
    }

    return written;
}

class ClapPluginInstance {
public:
    static constexpr std::size_t kMaxBlockNoteEvents = 256;
    static constexpr std::size_t kMaxBlockParamEvents = 256;
    static constexpr std::size_t kMaxBlockTotalEvents = kMaxBlockNoteEvents + kMaxBlockParamEvents;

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

    // Main thread, before activate(): give the plugin its own input buffers instead of processing in
    // place (the safe choice for plugins that do not declare in-place support). Allocates in activate().
    void setSeparateInput(bool separate) noexcept { separateInput_ = separate; }

    // Audio thread. Asks the plugin to forget its tails (CLAP plugin->reset). Only while processing.
    void reset() noexcept;

    // Queries CLAP_EXT_LATENCY if exposed by the plugin
    [[nodiscard]] std::uint32_t getReportedLatencySamples() const noexcept;

    // Queries CLAP_EXT_PARAMS for the first parameter ID and default value if available.
    [[nodiscard]] bool tryGetFirstParam(clap_id& outId, double& outDefaultValue) const noexcept;

    // Zero-allocation audio-thread helper to queue a parameter event before processStereo().
    // Queued events are consumed and cleared at the end of processStereo().
    bool queueParamValue(
        clap_id paramId,
        double value,
        std::uint32_t sampleOffset = 0,
        void* cookie = nullptr
    ) noexcept;

    void clearQueuedParamValues() noexcept {
        queuedParamCount_.store(0u, std::memory_order_release);
    }

    // Zero-allocation audio-thread processing for stereo buffers with optional MIDI,
    // parameter events, and Transport.
    // Callers should ensure left.size() == right.size() <= maxFrames passed to activate().
    bool processStereo(
        std::span<float> left,
        std::span<float> right,
        std::int64_t steadyTimeSamples = 0,
        std::span<const MidiEvent> midiEvents = {},
        const Transport* transport = nullptr,
        std::size_t transportBlockStartFrame = 0,
        std::span<const ClapParamEvent> paramEvents = {}
    ) noexcept;

private:
    enum class EventKind : std::uint8_t {
        Note,
        Param
    };

    struct BlockEventRef {
        EventKind kind{EventKind::Note};
        std::uint16_t index{0};
        std::uint32_t time{0};
    };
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
    bool separateInput_{false};
    std::vector<float> inScratchL_;
    std::vector<float> inScratchR_;
    std::string lastError_;

    // Preallocated audio-thread buffer & event descriptors (zero heap allocations in processStereo)
    std::array<float*, 2> inputChannelPtrs_{{nullptr, nullptr}};
    std::array<float*, 2> outputChannelPtrs_{{nullptr, nullptr}};
    clap_audio_buffer_t inputBuffer_{};
    clap_audio_buffer_t outputBuffer_{};
    clap_event_transport_t transportEvent_{};
    std::array<clap_event_note_t, kMaxBlockNoteEvents> blockNoteEvents_{};
    std::array<clap_event_param_value_t, kMaxBlockParamEvents> blockParamEvents_{};
    std::array<BlockEventRef, kMaxBlockTotalEvents> orderedBlockEvents_{};
    std::uint32_t blockNoteEventCount_{0};
    std::uint32_t blockParamEventCount_{0};
    std::atomic<std::uint32_t> queuedParamCount_{0};
    std::uint32_t orderedBlockEventCount_{0};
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
    // Like createInstance, but the instance is built in place on the heap and never moved. Use this
    // one: the plugin keeps a pointer to the instance's host struct, and moving the instance would
    // leave that pointer dangling.
    [[nodiscard]] std::unique_ptr<ClapPluginInstance> createInstanceInPlace(const std::string& pluginId);

private:
    void releaseHandleOnly() noexcept;

    std::string path_;
    void* handle_{nullptr};
    const clap_plugin_entry_t* entry_{nullptr};
    const clap_plugin_factory_t* factory_{nullptr};
    std::string lastError_;
};

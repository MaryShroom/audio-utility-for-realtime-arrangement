#pragma once

#include "Transport.hpp"
#include "MidiInput.hpp"
#include "AutomationLane.hpp"

#include <clap/clap.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>
#include <algorithm>

struct ClapPluginInfo {
    std::string id;
    std::string name;
    std::string version;
    std::string vendor;
    bool audioEffect{false};   // its features include "audio-effect"
};

// One parameter a plugin lets the host automate (CLAP params extension). Main thread.
struct ClapParamInfo {
    clap_id id{CLAP_INVALID_ID};
    std::string name;
    std::string module;   // where it sits in the plugin's own tree ("Filter"), may be empty
    double minValue{0.0};
    double maxValue{1.0};
    double defaultValue{0.0};
    bool stepped{false};   // whole numbers only (a switch or a list of choices)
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
    double framesPerBeat,   // sampleRate * 60 / bpm: the lane's points are in beats
    clap_id paramId,
    std::span<ClapParamEvent> outEvents,
    void* cookie = nullptr
) noexcept {
    if (numFrames == 0 || outEvents.empty() || !(framesPerBeat > 0.0)) {
        return 0;
    }

    const std::size_t maxCount = std::min(numFrames, outEvents.size());
    std::size_t written = 0;

    // Emit initial value at block start (sampleOffset = 0)
    outEvents[written++] = ClapParamEvent{
        .paramId = paramId,
        .value = static_cast<double>(lane.valueAtFrame(startFrame, framesPerBeat)),
        .sampleOffset = 0u,
        .cookie = cookie
    };

    if (lane.points().empty() || written >= maxCount) {
        return written;
    }

    const std::size_t endFrame = startFrame + numFrames;
    // One event at the block start and one at each point inside it. A plugin parameter moves in steps, so a
    // Linear or Smooth segment is a staircase of the point values (right for Hold); a finer ramp is later.
    for (const AutomationPoint& pt : lane.points()) {
        if (written >= maxCount) break;
        const double ptFrameD = pt.beat * framesPerBeat;
        if (!(ptFrameD < static_cast<double>(endFrame))) {
            break;
        }
        const std::size_t ptFrame = static_cast<std::size_t>(ptFrameD);
        if (ptFrame <= startFrame) {
            continue;
        }
        outEvents[written++] = ClapParamEvent{
            .paramId = paramId,
            .value = static_cast<double>(pt.value),
            .sampleOffset = static_cast<std::uint32_t>(ptFrame - startFrame),
            .cookie = cookie
        };
    }

    return written;
}

// A window the host makes for a plugin that cannot open its own (many plugins only draw inside a
// window the host gives them: "embedded"). Implemented by the UI (SDL); ClapHost knows no SDL.
class ClapEmbedWindow {
public:
    virtual ~ClapEmbedWindow() = default;
    // A hidden X11 window of this size. False: no such window can be made (for example native Wayland).
    virtual bool create(const char* title, std::uint32_t width, std::uint32_t height) = 0;
    [[nodiscard]] virtual unsigned long x11Id() const = 0;   // the native window the plugin draws into
    virtual void setSize(std::uint32_t width, std::uint32_t height) = 0;
    virtual void show() = 0;
    [[nodiscard]] virtual bool closeRequested() const = 0;   // the user pressed the window's close button
};
using ClapEmbedFactory = std::unique_ptr<ClapEmbedWindow> (*)();

class ClapPluginInstance {
    friend struct ClapHostBridge;   // the host callbacks the plugin calls (ClapHost.cpp)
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

    // Main thread, after activate(): how the plugin lays out its audio ports, e.g. "in [2] out [2]"
    // (channels per port; "in [1 sidechain:2] out [1]": a mono plugin with a second input).
    [[nodiscard]] std::string portsSummary() const;

    // Audio thread. Asks the plugin to forget its tails (CLAP plugin->reset). Only while processing.
    void reset() noexcept;

    // ---- Main thread: the plugin's own window and its saved settings ----
    // The window is a floating one (the plugin opens its own top-level window, X11 first, then Wayland).
    [[nodiscard]] bool hasGui() const noexcept { return guiExt_ != nullptr; }
    [[nodiscard]] bool guiOpen() const noexcept { return guiOpen_; }
    bool openGui(const std::string& title, std::string& why);
    void closeGui() noexcept;
    // The plugin's settings as an opaque blob (CLAP state extension). False: no state, or it failed.
    bool saveState(std::vector<std::uint8_t>& out);
    bool loadState(const std::vector<std::uint8_t>& in);
    // True once after the plugin said its settings changed (or its window closed).
    [[nodiscard]] bool takeStateDirty() noexcept { return stateDirty_.exchange(false, std::memory_order_acq_rel); }

    // Once per UI frame, main thread: runs the timers, the file-descriptor watches and the callbacks
    // the plugins asked for (a plugin window does not work without this), and finishes closing windows.
    static void pumpAll() noexcept;

    // Changes a plugin makes on its own (in its window) reach the sound only through the host: the
    // plugin hands them out as events (or asks for a flush) and the host gives them back on the next
    // block. This number goes up each time a plugin does that, so the audio thread can run an idle
    // block for it even when nothing plays. (Audio thread: compare with the last number seen.)
    [[nodiscard]] static std::uint32_t flushGeneration() noexcept;
    static void requestIdleFlush() noexcept;   // a plugin asked for a flush / for processing
    // Goes up each time a plugin says its latency changed (latency.changed, or request_restart). The UI
    // thread compares it with the last number seen and asks the mixer to add the latencies up again.
    [[nodiscard]] static std::uint32_t latencyGeneration() noexcept;
    // True while some plugin has a window open or a timer running: the UI should wake up often.
    [[nodiscard]] static bool needsFastPump() noexcept;
    // The thread that calls pumpAll (for the plugin's thread check). Call once at start.
    static void setMainThread() noexcept;
    // How to make a window for a plugin that has no floating window of its own (null: none).
    static void setEmbedFactory(ClapEmbedFactory factory) noexcept;

    // Queries CLAP_EXT_LATENCY if exposed by the plugin
    [[nodiscard]] std::uint32_t getReportedLatencySamples() const noexcept;

    // Queries CLAP_EXT_PARAMS for the first parameter ID and default value if available.
    [[nodiscard]] bool tryGetFirstParam(clap_id& outId, double& outDefaultValue) const noexcept;

    // ---- Main thread: the parameters a lane can move ----
    // The plugin's automatable parameters (not hidden, not read-only). Built on the first call and again after
    // the plugin said its parameters changed. The list stays valid until the next call.
    [[nodiscard]] const std::vector<ClapParamInfo>& params();
    [[nodiscard]] const ClapParamInfo* findParam(clap_id id);
    [[nodiscard]] const std::string& pluginId() const noexcept { return pluginId_; }

    // Audio thread: settings the plugin changed itself (in its window) while the last blocks ran, newest last.
    // A lane uses them to notice a hand on the knob. Cleared with clearParamMoves().
    struct ParamMove {
        clap_id id{CLAP_INVALID_ID};
        double value{0.0};
    };
    [[nodiscard]] std::span<const ParamMove> paramMoves() const noexcept { return {moved_.data(), movedCount_}; }
    void clearParamMoves() noexcept { movedCount_ = 0; }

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

    // More than one audio input port: the second one is a sidechain.
    [[nodiscard]] bool hasSidechainInput() const noexcept { return inPorts_ > 1; }
    // Audio thread. The sidechain sound for the next processStereo() call only (empty = silence).
    void setSidechain(std::span<const float> left, std::span<const float> right) noexcept {
        scLeft_ = left;
        scRight_ = right;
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
    void pumpOne() noexcept;
    void registerSelf() noexcept;
    void unregisterSelf() noexcept;
    void copyHostState(ClapPluginInstance& other) noexcept;   // for the move operations

    void* dlHandle_{nullptr};
    const clap_plugin_entry_t* entry_{nullptr};
    const clap_plugin_factory_t* factory_{nullptr};
    const clap_plugin_t* plugin_{nullptr};
    const clap_plugin_latency_t* latencyExt_{nullptr};
    const clap_plugin_gui_t* guiExt_{nullptr};
    const clap_plugin_state_t* stateExt_{nullptr};
    const clap_plugin_timer_support_t* timerExt_{nullptr};
    const clap_plugin_posix_fd_support_t* fdExt_{nullptr};
    struct Timer { clap_id id{0}; std::uint32_t periodMs{0}; std::uint64_t nextMs{0}; };
    struct FdWatch { int fd{-1}; std::uint32_t flags{0}; };
    std::vector<Timer> timers_;
    std::vector<FdWatch> fds_;
    clap_id nextTimerId_{1};
    bool guiCreated_{false};
    std::unique_ptr<ClapEmbedWindow> embedWin_;   // set while the window is one we made for the plugin
    bool guiOpen_{false};
    std::atomic<bool> guiClosedByPlugin_{false};
    std::atomic<bool> guiWasDestroyed_{false};
    std::atomic<bool> callbackRequested_{false};
    std::atomic<bool> stateDirty_{false};

    std::string pluginId_;
    std::string hostName_;
    std::string hostVersion_;
    clap_host_t host_{};

    double sampleRate_{48000.0};
    bool active_{false};
    bool processing_{false};
    bool separateInput_{false};

    // The plugin's audio ports (from the audio-ports extension; none reported: one stereo in, one stereo out).
    // Port 0 gets the track's audio (a mono port gets L+R mixed down and its output goes to both sides);
    // any other input port gets silence, any other output port is thrown away.
    static constexpr std::size_t kMaxPorts = 4;
    static constexpr std::size_t kMaxChannels = 8;
    std::uint32_t inPorts_{1}, outPorts_{1};
    std::array<std::uint32_t, kMaxPorts> inPortCh_{{2, 0, 0, 0}}, outPortCh_{{2, 0, 0, 0}};
    std::vector<float> monoIn_, monoOut_, silence_, sink_, scMono_;
    std::span<const float> scLeft_, scRight_;   // the sidechain sound of this block (see setSidechain)
    std::array<std::array<float*, kMaxChannels>, kMaxPorts> inPortPtrs_{}, outPortPtrs_{};
    std::array<clap_audio_buffer_t, kMaxPorts> inPortBufs_{}, outPortBufs_{};
    void queryPorts() noexcept;
    std::atomic<bool> processError_{false};   // set on the audio thread, reported by pumpAll
    // Parameter changes the plugin pushed out of process(); given back as input events on the next block
    // (audio thread only).
    static constexpr std::size_t kMaxEcho = 64;
    std::array<clap_event_param_value_t, kMaxEcho> echo_{};
    std::uint32_t echoCount_{0};
    static constexpr std::size_t kMaxMoves = 64;
    std::array<ParamMove, kMaxMoves> moved_{};
    std::size_t movedCount_{0};
    // The parameter list (see params()).
    const clap_plugin_params_t* paramsExt() const noexcept;
    std::vector<ClapParamInfo> paramList_;
    std::unordered_map<clap_id, std::size_t> paramIndex_;
    std::atomic<bool> paramsDirty_{true};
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

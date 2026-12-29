#include "ClapHost.hpp"

#include <dlfcn.h>
#include <poll.h>

#include <algorithm>
#include <chrono>
#include <iostream>
#include <mutex>
#include <thread>
#include <utility>
#include <cmath>
#include <cstring>

namespace {
thread_local bool tlAudioThread = false;   // true on the thread that has called processStereo
ClapEmbedFactory gEmbedFactory = nullptr;

// start_processing / stop_processing are "audio thread" calls. They are made from the UI thread here, at
// a moment when no audio block can be inside the plugin (it is not in a chain yet, or has just left it),
// so for the plugin's thread check this thread is the audio thread for the length of the call.
struct AsAudioThread {
    bool previous;
    AsAudioThread() noexcept : previous(tlAudioThread) { tlAudioThread = true; }
    ~AsAudioThread() { tlAudioThread = previous; }
};
}

std::uint32_t ClapPluginInstance::inEventsSize(const clap_input_events_t* list) noexcept {
    if (!list || !list->ctx) return 0;
    const auto* self = static_cast<const ClapPluginInstance*>(list->ctx);
    return self->orderedBlockEventCount_;
}

const clap_event_header_t* ClapPluginInstance::inEventsGet(
    const clap_input_events_t* list,
    std::uint32_t index
) noexcept {
    if (!list || !list->ctx) return nullptr;
    const auto* self = static_cast<const ClapPluginInstance*>(list->ctx);
    if (index >= self->orderedBlockEventCount_) return nullptr;

    const BlockEventRef& ref = self->orderedBlockEvents_[index];
    if (ref.kind == EventKind::Note) {
        if (ref.index >= self->blockNoteEventCount_) return nullptr;
        return &self->blockNoteEvents_[ref.index].header;
    }
    if (ref.index >= self->blockParamEventCount_) return nullptr;
    return &self->blockParamEvents_[ref.index].header;
}

namespace {
std::atomic<std::uint32_t> gFlushGen{0};
std::atomic<std::uint32_t> gLatencyGen{0};
}

std::uint32_t ClapPluginInstance::flushGeneration() noexcept { return gFlushGen.load(std::memory_order_relaxed); }
void ClapPluginInstance::requestIdleFlush() noexcept { gFlushGen.fetch_add(1, std::memory_order_relaxed); }
std::uint32_t ClapPluginInstance::latencyGeneration() noexcept { return gLatencyGen.load(std::memory_order_relaxed); }

bool ClapPluginInstance::outEventsTryPush(
    const clap_output_events_t* list,
    const clap_event_header_t* event
) noexcept {
    if (list == nullptr || list->ctx == nullptr || event == nullptr) return false;
    auto* self = static_cast<ClapPluginInstance*>(list->ctx);
    if (event->space_id != CLAP_CORE_EVENT_SPACE_ID) return false;
    // A setting changed in the plugin's window: keep it, give it back to the plugin next block, and note that the
    // project's settings changed. (A plugin that waits for the host to hand its own changes back, as LSP's do,
    // got no change of sound and no saved value while this said "no".)
    if (event->type == CLAP_EVENT_PARAM_VALUE && event->size >= sizeof(clap_event_param_value_t)) {
        if (self->echoCount_ < kMaxEcho) {
            const auto* pv = reinterpret_cast<const clap_event_param_value_t*>(event);
            self->echo_[self->echoCount_++] = *pv;
            if (self->movedCount_ < kMaxMoves) self->moved_[self->movedCount_++] = ParamMove{pv->param_id, pv->value};
            self->stateDirty_.store(true, std::memory_order_relaxed);
            requestIdleFlush();   // (one more block, so the echo gets delivered even when nothing plays)
        }
    }
    return true;   // gestures and the rest: nothing to do with them
}

ClapPluginInstance::ClapPluginInstance(
    void* dlHandle,
    const clap_plugin_entry_t* entry,
    const clap_plugin_factory_t* factory,
    const std::string& pluginId,
    const std::string& hostName,
    const std::string& hostVersion
)
    : dlHandle_(dlHandle),
      entry_(entry),
      factory_(factory),
      pluginId_(pluginId),
      hostName_(hostName),
      hostVersion_(hostVersion) {
    inEvents_.ctx = this;
    inEvents_.size = &ClapPluginInstance::inEventsSize;
    inEvents_.get = &ClapPluginInstance::inEventsGet;

    outEvents_.ctx = this;
    outEvents_.try_push = &ClapPluginInstance::outEventsTryPush;

    inputBuffer_.data32 = inputChannelPtrs_.data();
    inputBuffer_.data64 = nullptr;
    inputBuffer_.channel_count = 2;
    inputBuffer_.latency = 0;
    inputBuffer_.constant_mask = 0;

    outputBuffer_.data32 = outputChannelPtrs_.data();
    outputBuffer_.data64 = nullptr;
    outputBuffer_.channel_count = 2;
    outputBuffer_.latency = 0;
    outputBuffer_.constant_mask = 0;

    if (!factory_ || !factory_->create_plugin) {
        lastError_ = "Invalid CLAP plugin factory";
        release();
        return;
    }

    host_.clap_version = CLAP_VERSION;   // 0.0.0 here made plugins that check it (LSP) refuse to be created
    host_.host_data = this;
    host_.name = hostName_.c_str();
    host_.vendor = "MaryShroom";
    host_.url = "";
    host_.version = hostVersion_.c_str();
    host_.get_extension = &ClapPluginInstance::hostGetExtension;
    host_.request_restart = &ClapPluginInstance::hostRequestRestart;
    host_.request_process = &ClapPluginInstance::hostRequestProcess;
    host_.request_callback = &ClapPluginInstance::hostRequestCallback;

    plugin_ = factory_->create_plugin(factory_, &host_, pluginId.c_str());
    if (!plugin_) {
        lastError_ = "CLAP factory create_plugin failed for id: " + pluginId;
        release();
        return;
    }

    if (plugin_->init && !plugin_->init(plugin_)) {
        lastError_ = "CLAP plugin init() returned false";
        release();
        return;
    }

    if (plugin_->get_extension) {
        latencyExt_ = static_cast<const clap_plugin_latency_t*>(
            plugin_->get_extension(plugin_, CLAP_EXT_LATENCY)
        );
        guiExt_ = static_cast<const clap_plugin_gui_t*>(plugin_->get_extension(plugin_, CLAP_EXT_GUI));
        stateExt_ = static_cast<const clap_plugin_state_t*>(plugin_->get_extension(plugin_, CLAP_EXT_STATE));
        timerExt_ = static_cast<const clap_plugin_timer_support_t*>(plugin_->get_extension(plugin_, CLAP_EXT_TIMER_SUPPORT));
        fdExt_ = static_cast<const clap_plugin_posix_fd_support_t*>(plugin_->get_extension(plugin_, CLAP_EXT_POSIX_FD_SUPPORT));
        if (guiExt_ != nullptr && (!guiExt_->create || !guiExt_->destroy || !guiExt_->show || !guiExt_->is_api_supported)) guiExt_ = nullptr;
        if (stateExt_ != nullptr && (!stateExt_->save || !stateExt_->load)) stateExt_ = nullptr;
    }
    registerSelf();
}

ClapPluginInstance::~ClapPluginInstance() noexcept {
    release();
}

ClapPluginInstance::ClapPluginInstance(ClapPluginInstance&& other) noexcept
    : dlHandle_(std::exchange(other.dlHandle_, nullptr)),
      entry_(std::exchange(other.entry_, nullptr)),
      factory_(std::exchange(other.factory_, nullptr)),
      plugin_(std::exchange(other.plugin_, nullptr)),
      latencyExt_(std::exchange(other.latencyExt_, nullptr)),
      pluginId_(std::move(other.pluginId_)),
      hostName_(std::move(other.hostName_)),
      hostVersion_(std::move(other.hostVersion_)),
      host_(other.host_),
      sampleRate_(other.sampleRate_),
      active_(std::exchange(other.active_, false)),
      processing_(std::exchange(other.processing_, false)),
      lastError_(std::move(other.lastError_)),
      inputChannelPtrs_(other.inputChannelPtrs_),
      outputChannelPtrs_(other.outputChannelPtrs_),
      inputBuffer_(other.inputBuffer_),
      outputBuffer_(other.outputBuffer_),
      transportEvent_(other.transportEvent_),
      blockNoteEvents_(other.blockNoteEvents_),
      blockParamEvents_(other.blockParamEvents_),
      orderedBlockEvents_(other.orderedBlockEvents_),
      blockNoteEventCount_(std::exchange(other.blockNoteEventCount_, 0u)),
      blockParamEventCount_(std::exchange(other.blockParamEventCount_, 0u)),
      queuedParamCount_(other.queuedParamCount_.exchange(0u, std::memory_order_acq_rel)),
      orderedBlockEventCount_(std::exchange(other.orderedBlockEventCount_, 0u)),
      inEvents_(other.inEvents_),
      outEvents_(other.outEvents_) {
    if (plugin_) {
        host_.host_data = this;
        inputBuffer_.data32 = inputChannelPtrs_.data();
        outputBuffer_.data32 = outputChannelPtrs_.data();
        inEvents_.ctx = this;
        outEvents_.ctx = this;
    }
    copyHostState(other);
    registerSelf();
}

ClapPluginInstance& ClapPluginInstance::operator=(ClapPluginInstance&& other) noexcept {
    if (this != &other) {
        release();
        dlHandle_ = std::exchange(other.dlHandle_, nullptr);
        entry_ = std::exchange(other.entry_, nullptr);
        factory_ = std::exchange(other.factory_, nullptr);
        plugin_ = std::exchange(other.plugin_, nullptr);
        latencyExt_ = std::exchange(other.latencyExt_, nullptr);
        pluginId_ = std::move(other.pluginId_);
        paramsDirty_.store(true);
        hostName_ = std::move(other.hostName_);
        hostVersion_ = std::move(other.hostVersion_);
        host_ = other.host_;
        sampleRate_ = other.sampleRate_;
        active_ = std::exchange(other.active_, false);
        processing_ = std::exchange(other.processing_, false);
        lastError_ = std::move(other.lastError_);
        inputChannelPtrs_ = other.inputChannelPtrs_;
        outputChannelPtrs_ = other.outputChannelPtrs_;
        inputBuffer_ = other.inputBuffer_;
        outputBuffer_ = other.outputBuffer_;
        transportEvent_ = other.transportEvent_;
        blockNoteEvents_ = other.blockNoteEvents_;
        blockParamEvents_ = other.blockParamEvents_;
        orderedBlockEvents_ = other.orderedBlockEvents_;
        blockNoteEventCount_ = std::exchange(other.blockNoteEventCount_, 0u);
        blockParamEventCount_ = std::exchange(other.blockParamEventCount_, 0u);
        queuedParamCount_.store(
            other.queuedParamCount_.exchange(0u, std::memory_order_acq_rel),
            std::memory_order_release
        );
        orderedBlockEventCount_ = std::exchange(other.orderedBlockEventCount_, 0u);
        inEvents_ = other.inEvents_;
        outEvents_ = other.outEvents_;
        if (plugin_) {
            host_.host_data = this;
            inputBuffer_.data32 = inputChannelPtrs_.data();
            outputBuffer_.data32 = outputChannelPtrs_.data();
            inEvents_.ctx = this;
            outEvents_.ctx = this;
        }
        copyHostState(other);
        registerSelf();
    }
    return *this;
}

void ClapPluginInstance::copyHostState(ClapPluginInstance& other) noexcept {
    guiExt_ = std::exchange(other.guiExt_, nullptr);
    stateExt_ = std::exchange(other.stateExt_, nullptr);
    timerExt_ = std::exchange(other.timerExt_, nullptr);
    fdExt_ = std::exchange(other.fdExt_, nullptr);
    timers_ = std::move(other.timers_);
    fds_ = std::move(other.fds_);
    other.timers_.clear();
    other.fds_.clear();
    nextTimerId_ = other.nextTimerId_;
    guiCreated_ = std::exchange(other.guiCreated_, false);
    embedWin_ = std::move(other.embedWin_);
    guiOpen_ = std::exchange(other.guiOpen_, false);
    guiClosedByPlugin_.store(other.guiClosedByPlugin_.exchange(false));
    guiWasDestroyed_.store(other.guiWasDestroyed_.exchange(false));
    callbackRequested_.store(other.callbackRequested_.exchange(false));
    stateDirty_.store(other.stateDirty_.exchange(false));
}

void ClapPluginInstance::release() noexcept {
    closeGui();   // the window goes before the plugin does
    timers_.clear();
    fds_.clear();
    unregisterSelf();
    stopProcessing();
    deactivate();
    if (plugin_) {
        if (plugin_->destroy) {
            plugin_->destroy(plugin_);
        }
        plugin_ = nullptr;
    }
    latencyExt_ = nullptr;
    guiExt_ = nullptr;
    stateExt_ = nullptr;
    timerExt_ = nullptr;
    fdExt_ = nullptr;
    factory_ = nullptr;
    if (entry_) {
        if (entry_->deinit) {
            entry_->deinit();
        }
        entry_ = nullptr;
    }
    if (dlHandle_) {
        dlclose(dlHandle_);
        dlHandle_ = nullptr;
    }
}

bool ClapPluginInstance::activate(
    double sampleRate,
    std::uint32_t minFrames,
    std::uint32_t maxFrames
) noexcept {
    if (!plugin_ || !plugin_->activate) return false;
    if (active_) return true;

    const double safeSr = (sampleRate > 0.0 && std::isfinite(sampleRate)) ? sampleRate : 48000.0;
    const std::uint32_t safeMin = (minFrames > 0) ? minFrames : 1u;
    const std::uint32_t safeMax = std::max(safeMin, maxFrames);
    if (!plugin_->activate(plugin_, safeSr, safeMin, safeMax)) {
        lastError_ = "CLAP plugin activate() failed";
        return false;
    }
    sampleRate_ = safeSr;
    active_ = true;
    queryPorts();
    if (separateInput_) {
        inScratchL_.assign(safeMax, 0.0f);
        inScratchR_.assign(safeMax, 0.0f);
    }
    monoIn_.assign(safeMax, 0.0f);
    monoOut_.assign(safeMax, 0.0f);
    scMono_.assign(safeMax, 0.0f);
    silence_.assign(safeMax, 0.0f);
    sink_.assign(safeMax, 0.0f);
    return true;
}

void ClapPluginInstance::queryPorts() noexcept {
    inPorts_ = outPorts_ = 1;   // (what a plugin without the extension gets)
    inPortCh_ = {{2, 0, 0, 0}};
    outPortCh_ = {{2, 0, 0, 0}};
    if (!plugin_ || !plugin_->get_extension) return;
    const auto* ext = static_cast<const clap_plugin_audio_ports_t*>(plugin_->get_extension(plugin_, CLAP_EXT_AUDIO_PORTS));
    if (ext == nullptr || ext->count == nullptr || ext->get == nullptr) return;
    for (int dir = 0; dir < 2; ++dir) {
        const bool isInput = dir == 0;
        const std::uint32_t total = ext->count(plugin_, isInput);
        const std::uint32_t used = std::min<std::uint32_t>(total, static_cast<std::uint32_t>(kMaxPorts));
        auto& chans = isInput ? inPortCh_ : outPortCh_;
        chans = {{0, 0, 0, 0}};
        for (std::uint32_t i = 0; i < used; ++i) {
            clap_audio_port_info_t info{};
            if (!ext->get(plugin_, i, isInput, &info)) { chans[i] = 2; continue; }
            chans[i] = std::clamp<std::uint32_t>(info.channel_count, 1u, static_cast<std::uint32_t>(kMaxChannels));
        }
        (isInput ? inPorts_ : outPorts_) = used;
    }
}

std::string ClapPluginInstance::portsSummary() const {
    std::string s;
    for (int dir = 0; dir < 2; ++dir) {
        const auto& chans = dir == 0 ? inPortCh_ : outPortCh_;
        const std::uint32_t n = dir == 0 ? inPorts_ : outPorts_;
        s += dir == 0 ? "in [" : " out [";
        for (std::uint32_t i = 0; i < n; ++i) {
            if (i > 0) s += ' ';
            s += std::to_string(chans[i]);
        }
        s += ']';
    }
    return s;
}

void ClapPluginInstance::reset() noexcept {
    if (plugin_ && processing_ && plugin_->reset) plugin_->reset(plugin_);
}

void ClapPluginInstance::deactivate() noexcept {
    stopProcessing();
    if (plugin_ && active_ && plugin_->deactivate) {
        plugin_->deactivate(plugin_);
    }
    active_ = false;
}

bool ClapPluginInstance::startProcessing() noexcept {
    if (!plugin_ || !active_) return false;
    if (processing_) return true;
    const AsAudioThread audioScope;
    if (plugin_->start_processing && !plugin_->start_processing(plugin_)) {
        lastError_ = "CLAP plugin start_processing() failed";
        return false;
    }
    processing_ = true;
    return true;
}

void ClapPluginInstance::stopProcessing() noexcept {
    if (plugin_ && processing_ && plugin_->stop_processing) {
        const AsAudioThread audioScope;
        plugin_->stop_processing(plugin_);
    }
    processing_ = false;
}

std::uint32_t ClapPluginInstance::getReportedLatencySamples() const noexcept {
    if (!plugin_ || !latencyExt_ || !latencyExt_->get) {
        return 0u;
    }
    return latencyExt_->get(plugin_);
}

const clap_plugin_params_t* ClapPluginInstance::paramsExt() const noexcept {
    if (!plugin_ || !plugin_->get_extension) return nullptr;
    const auto* ext = static_cast<const clap_plugin_params_t*>(plugin_->get_extension(plugin_, CLAP_EXT_PARAMS));
    return (ext && ext->count && ext->get_info) ? ext : nullptr;
}

const std::vector<ClapParamInfo>& ClapPluginInstance::params() {
    if (!paramsDirty_.exchange(false, std::memory_order_acq_rel)) return paramList_;
    paramList_.clear();
    paramIndex_.clear();
    const clap_plugin_params_t* ext = paramsExt();
    if (ext == nullptr) return paramList_;
    const std::uint32_t n = ext->count(plugin_);
    paramList_.reserve(n);
    for (std::uint32_t i = 0; i < n; ++i) {
        clap_param_info_t info{};
        if (!ext->get_info(plugin_, i, &info)) continue;
        if ((info.flags & CLAP_PARAM_IS_HIDDEN) != 0u || (info.flags & CLAP_PARAM_IS_READONLY) != 0u) continue;
        if ((info.flags & CLAP_PARAM_IS_AUTOMATABLE) == 0u) continue;
        if (!std::isfinite(info.min_value) || !std::isfinite(info.max_value) || !(info.max_value > info.min_value)) continue;
        ClapParamInfo p;
        p.id = info.id;
        p.name = info.name;
        p.module = info.module;
        p.minValue = info.min_value;
        p.maxValue = info.max_value;
        p.defaultValue = std::isfinite(info.default_value) ? std::clamp(info.default_value, info.min_value, info.max_value) : info.min_value;
        p.stepped = (info.flags & CLAP_PARAM_IS_STEPPED) != 0u;
        paramIndex_.emplace(p.id, paramList_.size());
        paramList_.push_back(std::move(p));
    }
    return paramList_;
}

const ClapParamInfo* ClapPluginInstance::findParam(clap_id id) {
    const std::vector<ClapParamInfo>& list = params();
    const auto it = paramIndex_.find(id);
    return it == paramIndex_.end() ? nullptr : &list[it->second];
}

bool ClapPluginInstance::tryGetFirstParam(clap_id& outId, double& outDefaultValue) const noexcept {
    if (!plugin_ || !plugin_->get_extension) {
        return false;
    }

    const auto* paramsExt = static_cast<const clap_plugin_params_t*>(
        plugin_->get_extension(plugin_, CLAP_EXT_PARAMS)
    );
    if (!paramsExt || !paramsExt->count || !paramsExt->get_info) {
        return false;
    }

    if (paramsExt->count(plugin_) == 0u) {
        return false;
    }

    clap_param_info_t info{};
    if (!paramsExt->get_info(plugin_, 0u, &info)) {
        return false;
    }

    outId = info.id;
    outDefaultValue = std::isfinite(info.default_value) ? info.default_value : 0.0;
    return true;
}

bool ClapPluginInstance::queueParamValue(
    clap_id paramId,
    double value,
    std::uint32_t sampleOffset,
    void* cookie
) noexcept {
    if (!std::isfinite(value)) return false;

    const std::uint32_t idx = queuedParamCount_.load(std::memory_order_acquire);
    if (idx >= kMaxBlockParamEvents) return false;

    clap_event_param_value_t ev{};
    ev.header.size = sizeof(clap_event_param_value_t);
    ev.header.time = sampleOffset;
    ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    ev.header.type = CLAP_EVENT_PARAM_VALUE;
    ev.header.flags = 0;
    ev.param_id = paramId;
    ev.cookie = cookie;
    ev.note_id = -1;
    ev.port_index = -1;
    ev.channel = -1;
    ev.key = -1;
    ev.value = value;

    blockParamEvents_[idx] = ev;
    queuedParamCount_.store(idx + 1u, std::memory_order_release);
    return true;
}

bool ClapPluginInstance::processStereo(
    std::span<float> left,
    std::span<float> right,
    std::int64_t steadyTimeSamples,
    std::span<const MidiEvent> midiEvents,
    const Transport* transport,
    std::size_t transportBlockStartFrame,
    std::span<const ClapParamEvent> paramEvents
) noexcept {
    tlAudioThread = true;   // (for the plugin's thread check)
    if (!plugin_ || !active_ || !plugin_->process) {
        queuedParamCount_.store(0u, std::memory_order_release);
        return false;
    }
    const std::size_t n = std::min(left.size(), right.size());
    if (n == 0) {
        queuedParamCount_.store(0u, std::memory_order_release);
        return true;
    }

    blockNoteEventCount_ = 0;
    orderedBlockEventCount_ = 0;
    const std::uint32_t maxOffset = static_cast<std::uint32_t>(n - 1);

    for (const MidiEvent& ev : midiEvents) {
        if (blockNoteEventCount_ >= kMaxBlockNoteEvents) break;
        if (ev.type != MidiEventType::NoteOn && ev.type != MidiEventType::NoteOff) {
            continue;
        }

        const bool isNoteOn = (ev.type == MidiEventType::NoteOn && ev.data2 > 0);
        const std::uint32_t sampleOffset = std::min<std::uint32_t>(
            static_cast<std::uint32_t>(ev.sampleOffset),
            maxOffset
        );

        clap_event_note_t noteEv{};
        noteEv.header.size = sizeof(clap_event_note_t);
        noteEv.header.time = sampleOffset;
        noteEv.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        noteEv.header.type = isNoteOn ? CLAP_EVENT_NOTE_ON : CLAP_EVENT_NOTE_OFF;
        noteEv.header.flags = 0;
        noteEv.note_id = -1;
        noteEv.port_index = 0;
        noteEv.channel = static_cast<std::int16_t>(ev.channel & 0x0Fu);
        noteEv.key = static_cast<std::int16_t>(ev.data1 & 0x7Fu);
        noteEv.velocity = static_cast<double>(ev.data2 & 0x7Fu) / 127.0;

        const std::uint16_t idx = static_cast<std::uint16_t>(blockNoteEventCount_);
        blockNoteEvents_[blockNoteEventCount_++] = noteEv;

        if (orderedBlockEventCount_ < kMaxBlockTotalEvents) {
            orderedBlockEvents_[orderedBlockEventCount_++] = BlockEventRef{
                .kind = EventKind::Note,
                .index = idx,
                .time = sampleOffset
            };
        }
    }

    // Clamp any queued parameter events to the current block size
    const std::uint32_t rawQueued = queuedParamCount_.load(std::memory_order_acquire);
    std::uint32_t paramCount = std::min<std::uint32_t>(rawQueued, kMaxBlockParamEvents);
    for (std::uint32_t i = 0; i < paramCount; ++i) {
        const std::uint32_t clampedTime = std::min<std::uint32_t>(
            blockParamEvents_[i].header.time,
            maxOffset
        );
        blockParamEvents_[i].header.time = clampedTime;
        if (orderedBlockEventCount_ < kMaxBlockTotalEvents) {
            orderedBlockEvents_[orderedBlockEventCount_++] = BlockEventRef{
                .kind = EventKind::Param,
                .index = static_cast<std::uint16_t>(i),
                .time = clampedTime
            };
        }
    }
    queuedParamCount_.store(0u, std::memory_order_release);

    // Settings the plugin changed itself during the last block come back as input events (see outEventsTryPush)
    for (std::uint32_t i = 0; i < echoCount_ && paramCount < kMaxBlockParamEvents; ++i) {
        clap_event_param_value_t cEv = echo_[i];
        cEv.header.time = 0;
        const std::uint16_t idx = static_cast<std::uint16_t>(paramCount);
        blockParamEvents_[paramCount++] = cEv;
        if (orderedBlockEventCount_ < kMaxBlockTotalEvents) {
            orderedBlockEvents_[orderedBlockEventCount_++] = BlockEventRef{
                .kind = EventKind::Param, .index = idx, .time = 0};
        }
    }
    echoCount_ = 0;

    // Append explicit per-block parameter events
    for (const ClapParamEvent& pev : paramEvents) {
        if (paramCount >= kMaxBlockParamEvents) break;
        if (!std::isfinite(pev.value)) continue;

        const std::uint32_t clampedTime = std::min<std::uint32_t>(pev.sampleOffset, maxOffset);
        clap_event_param_value_t cEv{};
        cEv.header.size = sizeof(clap_event_param_value_t);
        cEv.header.time = clampedTime;
        cEv.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        cEv.header.type = CLAP_EVENT_PARAM_VALUE;
        cEv.header.flags = 0;
        cEv.param_id = pev.paramId;
        cEv.cookie = pev.cookie;
        cEv.note_id = -1;
        cEv.port_index = -1;
        cEv.channel = -1;
        cEv.key = -1;
        cEv.value = pev.value;

        const std::uint16_t idx = static_cast<std::uint16_t>(paramCount);
        blockParamEvents_[paramCount++] = cEv;
        if (orderedBlockEventCount_ < kMaxBlockTotalEvents) {
            orderedBlockEvents_[orderedBlockEventCount_++] = BlockEventRef{
                .kind = EventKind::Param,
                .index = idx,
                .time = clampedTime
            };
        }
    }

    blockParamEventCount_ = paramCount;

    // CLAP requires input events to be sorted by header.time
    std::stable_sort(
        orderedBlockEvents_.begin(),
        orderedBlockEvents_.begin() + orderedBlockEventCount_,
        [](const BlockEventRef& a, const BlockEventRef& b) noexcept {
            return a.time < b.time;
        }
    );

    const clap_event_transport_t* transportPtr = nullptr;
    if (transport != nullptr) {
        const TransportState tState = transport->state();
        const double bpm = transport->bpm();
        const double beats = transport->framesToBeats(transportBlockStartFrame, sampleRate_);
        const MusicalPosition pos = transport->positionAtFrames(transportBlockStartFrame, sampleRate_);
        const double bpb = transport->beatsPerBar();
        const double barStartBeats = (bpb > 0.0 && pos.bar > 0)
            ? static_cast<double>(pos.bar - 1) * bpb
            : 0.0;
        const std::int32_t barNumber =
            (pos.bar > 0) ? static_cast<std::int32_t>(pos.bar - 1) : 0;
        const int num = transport->timeSignatureNumerator();
        const int den = transport->timeSignatureDenominator();

        const std::uint32_t playingFlag =
            (tState == TransportState::Playing)
                ? static_cast<std::uint32_t>(CLAP_TRANSPORT_IS_PLAYING)
                : 0u;

        transportEvent_ = clap_event_transport_t{};
        transportEvent_.header.size = sizeof(clap_event_transport_t);
        transportEvent_.header.time = 0;
        transportEvent_.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        transportEvent_.header.type = CLAP_EVENT_TRANSPORT;
        transportEvent_.header.flags = 0;
        transportEvent_.flags =
            static_cast<std::uint32_t>(CLAP_TRANSPORT_HAS_TEMPO) |
            static_cast<std::uint32_t>(CLAP_TRANSPORT_HAS_BEATS_TIMELINE) |
            static_cast<std::uint32_t>(CLAP_TRANSPORT_HAS_TIME_SIGNATURE) |
            playingFlag;
        transportEvent_.tempo = bpm;
        transportEvent_.song_pos_beats = beats;
        transportEvent_.bar_start = barStartBeats;
        transportEvent_.bar_number = barNumber;
        transportEvent_.tsig_num = static_cast<std::uint16_t>(std::clamp(num, 1, 255));
        transportEvent_.tsig_denom = static_cast<std::uint16_t>(std::clamp(den, 1, 255));
        transportPtr = &transportEvent_;
    }

    // The track's audio goes to the first input port; the plugin writes its first output port back.
    if (n > silence_.size()) return false;   // (more frames than activate() was told: cannot happen, ClapEffect splits)
    const float* srcL = left.data();
    const float* srcR = right.data();
    if (separateInput_ && n <= inScratchL_.size() && n <= inScratchR_.size()) {
        std::copy_n(left.data(), n, inScratchL_.data());
        std::copy_n(right.data(), n, inScratchR_.data());
        srcL = inScratchL_.data();
        srcR = inScratchR_.data();
    }
    const std::uint32_t in0 = inPortCh_[0];
    if (inPorts_ > 0) {
        if (in0 == 1) {   // a mono port: the two sides mixed
            for (std::size_t i = 0; i < n; ++i) monoIn_[i] = 0.5f * (srcL[i] + srcR[i]);
        }
        for (std::uint32_t p = 0; p < inPorts_; ++p) {
            const std::uint32_t ch = inPortCh_[p];
            // Port 1 is the sidechain: the sound the host was given for it, else silence.
            const bool haveSc = p == 1 && scLeft_.size() >= n && scRight_.size() >= n;
            if (haveSc && ch == 1) {
                for (std::size_t i = 0; i < n; ++i) scMono_[i] = 0.5f * (scLeft_[i] + scRight_[i]);
            }
            for (std::uint32_t c = 0; c < kMaxChannels; ++c) {
                float* ptr = silence_.data();
                if (p == 0) {
                    if (in0 == 1) ptr = monoIn_.data();
                    else if (c == 0) ptr = const_cast<float*>(srcL);
                    else if (c == 1) ptr = const_cast<float*>(srcR);
                } else if (haveSc) {
                    if (ch == 1) ptr = c == 0 ? scMono_.data() : ptr;
                    else if (c == 0) ptr = const_cast<float*>(scLeft_.data());
                    else if (c == 1) ptr = const_cast<float*>(scRight_.data());
                }
                inPortPtrs_[p][c] = ptr;
            }
            inPortBufs_[p] = clap_audio_buffer_t{};
            inPortBufs_[p].data32 = inPortPtrs_[p].data();
            inPortBufs_[p].channel_count = ch;
            inPortBufs_[p].constant_mask = (p == 0 || haveSc) ? 0u : 0xFFFFFFFFu;
        }
    }
    for (std::uint32_t p = 0; p < outPorts_; ++p) {
        const std::uint32_t ch = outPortCh_[p];
        for (std::uint32_t c = 0; c < kMaxChannels; ++c) {
            float* ptr = sink_.data();
            if (p == 0) {
                if (ch == 1) ptr = monoOut_.data();
                else if (c == 0) ptr = left.data();
                else if (c == 1) ptr = right.data();
            }
            outPortPtrs_[p][c] = ptr;
        }
        outPortBufs_[p] = clap_audio_buffer_t{};
        outPortBufs_[p].data32 = outPortPtrs_[p].data();
        outPortBufs_[p].channel_count = ch;
    }

    clap_process_t proc{};
    proc.steady_time = steadyTimeSamples;
    proc.frames_count = static_cast<std::uint32_t>(n);
    proc.transport = transportPtr;
    proc.audio_inputs = inPorts_ > 0 ? inPortBufs_.data() : nullptr;
    proc.audio_outputs = outPorts_ > 0 ? outPortBufs_.data() : nullptr;
    proc.audio_inputs_count = inPorts_;
    proc.audio_outputs_count = outPorts_;
    proc.in_events = &inEvents_;
    proc.out_events = &outEvents_;

    const clap_process_status status = plugin_->process(plugin_, &proc);
    scLeft_ = scRight_ = {};   // (the sidechain sound is for one block)
    if (outPorts_ > 0 && outPortCh_[0] == 1) {   // a mono output goes to both sides
        std::copy_n(monoOut_.data(), n, left.data());
        std::copy_n(monoOut_.data(), n, right.data());
    }
    if (status == CLAP_PROCESS_ERROR) {
        processError_.store(true, std::memory_order_relaxed);
        return false;
    }
    return true;
}

namespace {

std::mutex gRegistryMutex;
std::vector<ClapPluginInstance*> gRegistry;
std::thread::id gMainThread;
std::atomic<bool> gMainThreadSet{false};

std::uint64_t nowMs() noexcept {
    using namespace std::chrono;
    return static_cast<std::uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

constexpr std::size_t kMaxStateBytes = 64u * 1024u * 1024u;   // a plugin state bigger than this is refused

struct ReadCtx {
    const std::vector<std::uint8_t>* data;
    std::size_t pos;
};

} // namespace

// The functions the plugin calls on the host. `host->host_data` is the ClapPluginInstance.
struct ClapHostBridge {
    static ClapPluginInstance* self(const clap_host_t* host) noexcept {
        return host != nullptr ? static_cast<ClapPluginInstance*>(host->host_data) : nullptr;
    }

    // gui
    static void guiResizeHintsChanged(const clap_host_t*) noexcept {}
    static bool guiRequestResize(const clap_host_t* host, std::uint32_t w, std::uint32_t h) noexcept {
        ClapPluginInstance* p = self(host);
        if (p == nullptr || !p->embedWin_) return false;   // (a floating window sizes itself)
        p->embedWin_->setSize(w, h);
        return true;
    }
    static bool guiRequestShow(const clap_host_t*) noexcept { return false; }
    static bool guiRequestHide(const clap_host_t*) noexcept { return false; }
    static void guiClosed(const clap_host_t* host, bool wasDestroyed) noexcept {
        if (ClapPluginInstance* p = self(host)) {
            p->guiWasDestroyed_.store(wasDestroyed);
            p->guiClosedByPlugin_.store(true);
        }
    }
    // timer-support
    static bool registerTimer(const clap_host_t* host, std::uint32_t periodMs, clap_id* id) noexcept {
        ClapPluginInstance* p = self(host);
        if (p == nullptr || id == nullptr) return false;
        ClapPluginInstance::Timer t;
        t.id = p->nextTimerId_++;
        t.periodMs = std::max<std::uint32_t>(periodMs, 10u);
        t.nextMs = nowMs() + t.periodMs;
        p->timers_.push_back(t);
        *id = t.id;
        return true;
    }
    static bool unregisterTimer(const clap_host_t* host, clap_id id) noexcept {
        ClapPluginInstance* p = self(host);
        if (p == nullptr) return false;
        const auto it = std::find_if(p->timers_.begin(), p->timers_.end(), [id](const ClapPluginInstance::Timer& t) { return t.id == id; });
        if (it == p->timers_.end()) return false;
        p->timers_.erase(it);
        return true;
    }
    // posix-fd-support
    static bool registerFd(const clap_host_t* host, int fd, clap_posix_fd_flags_t flags) noexcept {
        ClapPluginInstance* p = self(host);
        if (p == nullptr || fd < 0) return false;
        p->fds_.push_back(ClapPluginInstance::FdWatch{fd, flags});
        return true;
    }
    static bool modifyFd(const clap_host_t* host, int fd, clap_posix_fd_flags_t flags) noexcept {
        ClapPluginInstance* p = self(host);
        if (p == nullptr) return false;
        for (auto& w : p->fds_) if (w.fd == fd) { w.flags = flags; return true; }
        return false;
    }
    static bool unregisterFd(const clap_host_t* host, int fd) noexcept {
        ClapPluginInstance* p = self(host);
        if (p == nullptr) return false;
        const auto it = std::find_if(p->fds_.begin(), p->fds_.end(), [fd](const ClapPluginInstance::FdWatch& w) { return w.fd == fd; });
        if (it == p->fds_.end()) return false;
        p->fds_.erase(it);
        return true;
    }
    // thread-check
    static bool isMainThread(const clap_host_t*) noexcept {
        return !gMainThreadSet.load() || std::this_thread::get_id() == gMainThread;
    }
    static bool isAudioThread(const clap_host_t*) noexcept { return tlAudioThread; }
    // log
    static void log(const clap_host_t* host, clap_log_severity severity, const char* msg) noexcept {
        if (severity < CLAP_LOG_WARNING || msg == nullptr) return;   // only problems
        std::cerr << "AURA: plugin says: " << msg << '\n';
        (void)host;
    }
    // state
    static void stateMarkDirty(const clap_host_t* host) noexcept {
        if (ClapPluginInstance* p = self(host)) p->stateDirty_.store(true);
    }
    // params: a plugin asking for a flush gets one idle audio block (see rtAudioCallback)
    static void paramsRescan(const clap_host_t* host, clap_param_rescan_flags flags) noexcept {
        // New, removed or renamed parameters: the list is read again the next time somebody asks for it.
        if ((flags & (CLAP_PARAM_RESCAN_ALL | CLAP_PARAM_RESCAN_INFO)) != 0u) {
            if (ClapPluginInstance* p = self(host)) p->paramsDirty_.store(true, std::memory_order_release);
        }
    }
    static void paramsClear(const clap_host_t*, clap_id, clap_param_clear_flags) noexcept {}
    static void paramsRequestFlush(const clap_host_t*) noexcept { ClapPluginInstance::requestIdleFlush(); }
    // latency: the plugin reports a new value; the UI loop reads it (latency.get) and the mixer re-aligns
    static void latencyChanged(const clap_host_t*) noexcept { gLatencyGen.fetch_add(1, std::memory_order_relaxed); }
};

const void* ClapPluginInstance::hostGetExtension(const clap_host_t* /*host*/, const char* id) noexcept {
    if (id == nullptr) return nullptr;
    static const clap_host_gui_t gui{ClapHostBridge::guiResizeHintsChanged, ClapHostBridge::guiRequestResize,
                                     ClapHostBridge::guiRequestShow, ClapHostBridge::guiRequestHide, ClapHostBridge::guiClosed};
    static const clap_host_timer_support_t timer{ClapHostBridge::registerTimer, ClapHostBridge::unregisterTimer};
    static const clap_host_posix_fd_support_t fd{ClapHostBridge::registerFd, ClapHostBridge::modifyFd, ClapHostBridge::unregisterFd};
    static const clap_host_thread_check_t threads{ClapHostBridge::isMainThread, ClapHostBridge::isAudioThread};
    static const clap_host_log_t logger{ClapHostBridge::log};
    static const clap_host_state_t state{ClapHostBridge::stateMarkDirty};
    static const clap_host_params_t params{ClapHostBridge::paramsRescan, ClapHostBridge::paramsClear, ClapHostBridge::paramsRequestFlush};
    static const clap_host_latency_t latency{ClapHostBridge::latencyChanged};
    if (std::strcmp(id, CLAP_EXT_LATENCY) == 0) return &latency;
    if (std::strcmp(id, CLAP_EXT_GUI) == 0) return &gui;
    if (std::strcmp(id, CLAP_EXT_TIMER_SUPPORT) == 0) return &timer;
    if (std::strcmp(id, CLAP_EXT_POSIX_FD_SUPPORT) == 0) return &fd;
    if (std::strcmp(id, CLAP_EXT_THREAD_CHECK) == 0) return &threads;
    if (std::strcmp(id, CLAP_EXT_LOG) == 0) return &logger;
    if (std::strcmp(id, CLAP_EXT_STATE) == 0) return &state;
    if (std::strcmp(id, CLAP_EXT_PARAMS) == 0) return &params;
    return nullptr;
}

// A plugin asking for a restart usually changed its latency or ports. AURA does not deactivate and
// reactivate it; it only re-reads the latency (what the plugin reports now is used from the next block).
void ClapPluginInstance::hostRequestRestart(const clap_host_t* /*host*/) noexcept {
    gLatencyGen.fetch_add(1, std::memory_order_relaxed);
}
void ClapPluginInstance::hostRequestProcess(const clap_host_t* /*host*/) noexcept { requestIdleFlush(); }
void ClapPluginInstance::hostRequestCallback(const clap_host_t* host) noexcept {
    if (ClapPluginInstance* p = ClapHostBridge::self(host)) p->callbackRequested_.store(true);
}

void ClapPluginInstance::registerSelf() noexcept {
    if (plugin_ == nullptr) return;
    std::lock_guard<std::mutex> lock(gRegistryMutex);
    if (std::find(gRegistry.begin(), gRegistry.end(), this) == gRegistry.end()) gRegistry.push_back(this);
}

void ClapPluginInstance::unregisterSelf() noexcept {
    std::lock_guard<std::mutex> lock(gRegistryMutex);
    gRegistry.erase(std::remove(gRegistry.begin(), gRegistry.end(), this), gRegistry.end());
}

void ClapPluginInstance::setEmbedFactory(ClapEmbedFactory factory) noexcept {
    gEmbedFactory = factory;
}

void ClapPluginInstance::setMainThread() noexcept {
    gMainThread = std::this_thread::get_id();
    gMainThreadSet.store(true);
}

bool ClapPluginInstance::needsFastPump() noexcept {
    std::lock_guard<std::mutex> lock(gRegistryMutex);
    for (const ClapPluginInstance* p : gRegistry) {
        if (p->guiOpen_) return true;
    }
    return false;
}

void ClapPluginInstance::pumpAll() noexcept {
    std::vector<ClapPluginInstance*> all;
    {
        std::lock_guard<std::mutex> lock(gRegistryMutex);
        all = gRegistry;
    }
    for (ClapPluginInstance* p : all) {
        {
            std::lock_guard<std::mutex> lock(gRegistryMutex);   // (a callback may have destroyed it)
            if (std::find(gRegistry.begin(), gRegistry.end(), p) == gRegistry.end()) continue;
        }
        p->pumpOne();
    }
}

void ClapPluginInstance::pumpOne() noexcept {
    if (plugin_ == nullptr) return;
    if (callbackRequested_.exchange(false) && plugin_->on_main_thread) plugin_->on_main_thread(plugin_);
    if (processError_.exchange(false)) {
        std::cerr << "AURA: plugin " << (plugin_->desc && plugin_->desc->name ? plugin_->desc->name : "?")
                  << " reported a processing error (its sound is not used)\n";
    }

    if (timerExt_ != nullptr && timerExt_->on_timer && !timers_.empty()) {
        const std::uint64_t now = nowMs();
        std::vector<clap_id> due;
        for (Timer& t : timers_) {
            if (now >= t.nextMs) {
                t.nextMs = now + t.periodMs;
                due.push_back(t.id);
            }
        }
        for (const clap_id id : due) {
            const bool still = std::any_of(timers_.begin(), timers_.end(), [id](const Timer& t) { return t.id == id; });
            if (still) timerExt_->on_timer(plugin_, id);
        }
    }

    if (fdExt_ != nullptr && fdExt_->on_fd && !fds_.empty()) {
        std::vector<pollfd> pfds;
        for (const FdWatch& w : fds_) {
            short ev = 0;
            if (w.flags & CLAP_POSIX_FD_READ) ev |= POLLIN;
            if (w.flags & CLAP_POSIX_FD_WRITE) ev |= POLLOUT;
            pfds.push_back(pollfd{w.fd, ev, 0});
        }
        if (poll(pfds.data(), static_cast<nfds_t>(pfds.size()), 0) > 0) {
            for (const pollfd& pf : pfds) {
                if (pf.revents == 0) continue;
                std::uint32_t f = 0;
                if (pf.revents & POLLIN) f |= CLAP_POSIX_FD_READ;
                if (pf.revents & POLLOUT) f |= CLAP_POSIX_FD_WRITE;
                if (pf.revents & (POLLERR | POLLHUP | POLLNVAL)) f |= CLAP_POSIX_FD_ERROR;
                const bool still = std::any_of(fds_.begin(), fds_.end(), [&pf](const FdWatch& w) { return w.fd == pf.fd; });
                if (still) fdExt_->on_fd(plugin_, pf.fd, f);
            }
        }
    }

    if (embedWin_ && embedWin_->closeRequested()) {   // the user closed the window we made for the plugin
        closeGui();
    }
    if (guiClosedByPlugin_.exchange(false)) {   // the user closed the plugin's window
        const bool destroyed = guiWasDestroyed_.exchange(false);
        if (guiCreated_ && guiExt_ != nullptr && !destroyed) guiExt_->destroy(plugin_);
        guiCreated_ = false;
        guiOpen_ = false;
        stateDirty_.store(true);   // the settings may have changed in there
    }
}

bool ClapPluginInstance::openGui(const std::string& title, std::string& why) {
    if (plugin_ == nullptr || guiExt_ == nullptr) {
        why = "This plugin has no window.";
        return false;
    }
    if (guiOpen_) return true;
    if (!guiCreated_) {
        // 1. The plugin's own floating window.
        const char* apis[] = {CLAP_WINDOW_API_X11, CLAP_WINDOW_API_WAYLAND};
        for (const char* api : apis) {
            if (guiExt_->is_api_supported(plugin_, api, true) && guiExt_->create(plugin_, api, true)) {
                guiCreated_ = true;
                break;
            }
        }
        // 2. Else a window of ours for the plugin to draw into (embedded). Many plugins only do this.
        if (!guiCreated_) {
            if (gEmbedFactory == nullptr || !guiExt_->set_parent || !guiExt_->get_size ||
                !guiExt_->is_api_supported(plugin_, CLAP_WINDOW_API_X11, false)) {
                why = "This plugin cannot open a window here.";
                return false;
            }
            if (!guiExt_->create(plugin_, CLAP_WINDOW_API_X11, false)) {
                why = "The plugin could not create its window.";
                return false;
            }
            std::uint32_t w = 800, h = 600;
            if (!guiExt_->get_size(plugin_, &w, &h) || w == 0 || h == 0) { w = 800; h = 600; }
            std::unique_ptr<ClapEmbedWindow> win = gEmbedFactory();
            if (!win || !win->create(title.c_str(), w, h)) {
                guiExt_->destroy(plugin_);
                why = "Could not make a window for the plugin (it needs X11; native Wayland is not supported for this).";
                return false;
            }
            clap_window_t parent{};
            parent.api = CLAP_WINDOW_API_X11;
            parent.x11 = static_cast<clap_xwnd>(win->x11Id());
            embedWin_ = std::move(win);   // (set first: the plugin may ask for a resize while it attaches)
            if (!guiExt_->set_parent(plugin_, &parent)) {
                guiExt_->destroy(plugin_);
                embedWin_.reset();
                why = "The plugin would not attach to its window.";
                return false;
            }
            guiCreated_ = true;
        }
    }
    if (!embedWin_ && guiExt_->suggest_title) guiExt_->suggest_title(plugin_, title.c_str());
    if (!guiExt_->show(plugin_)) {
        guiExt_->destroy(plugin_);
        embedWin_.reset();
        guiCreated_ = false;
        why = "The plugin would not show its window.";
        return false;
    }
    if (embedWin_) embedWin_->show();
    guiOpen_ = true;
    guiClosedByPlugin_.store(false);
    return true;
}

void ClapPluginInstance::closeGui() noexcept {
    if (guiCreated_ && guiExt_ != nullptr) {
        if (guiOpen_ && guiExt_->hide) guiExt_->hide(plugin_);
        guiExt_->destroy(plugin_);
        stateDirty_.store(true);
    }
    embedWin_.reset();   // (after the plugin let go of it)
    guiCreated_ = false;
    guiOpen_ = false;
    guiClosedByPlugin_.store(false);
}

bool ClapPluginInstance::saveState(std::vector<std::uint8_t>& out) {
    out.clear();
    if (plugin_ == nullptr || stateExt_ == nullptr) return false;
    clap_ostream_t stream{};
    stream.ctx = &out;
    stream.write = [](const clap_ostream_t* s, const void* buffer, std::uint64_t size) -> std::int64_t {
        auto* v = static_cast<std::vector<std::uint8_t>*>(s->ctx);
        if (v->size() + size > kMaxStateBytes) return -1;
        const auto* p = static_cast<const std::uint8_t*>(buffer);
        v->insert(v->end(), p, p + size);
        return static_cast<std::int64_t>(size);
    };
    if (!stateExt_->save(plugin_, &stream)) {
        out.clear();
        return false;
    }
    return true;
}

bool ClapPluginInstance::loadState(const std::vector<std::uint8_t>& in) {
    if (plugin_ == nullptr || stateExt_ == nullptr || in.empty()) return false;
    ReadCtx ctx{&in, 0};
    clap_istream_t stream{};
    stream.ctx = &ctx;
    stream.read = [](const clap_istream_t* s, void* buffer, std::uint64_t size) -> std::int64_t {
        auto* c = static_cast<ReadCtx*>(s->ctx);
        const std::size_t left = c->data->size() - c->pos;
        const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(size, left));
        if (n > 0) std::memcpy(buffer, c->data->data() + c->pos, n);
        c->pos += n;
        return static_cast<std::int64_t>(n);
    };
    return stateExt_->load(plugin_, &stream);
}

ClapLibrary::ClapLibrary(const std::string& path) {
    open(path);
}

ClapLibrary::~ClapLibrary() noexcept {
    close();
}

ClapLibrary::ClapLibrary(ClapLibrary&& other) noexcept
    : path_(std::move(other.path_)),
      handle_(std::exchange(other.handle_, nullptr)),
      entry_(std::exchange(other.entry_, nullptr)),
      factory_(std::exchange(other.factory_, nullptr)),
      lastError_(std::move(other.lastError_)) {}

ClapLibrary& ClapLibrary::operator=(ClapLibrary&& other) noexcept {
    if (this != &other) {
        close();
        path_ = std::move(other.path_);
        handle_ = std::exchange(other.handle_, nullptr);
        entry_ = std::exchange(other.entry_, nullptr);
        factory_ = std::exchange(other.factory_, nullptr);
        lastError_ = std::move(other.lastError_);
    }
    return *this;
}

void ClapLibrary::releaseHandleOnly() noexcept {
    factory_ = nullptr;
    entry_ = nullptr;
    if (handle_) {
        dlclose(handle_);
        handle_ = nullptr;
    }
}

bool ClapLibrary::open(const std::string& path) {
    close();
    path_ = path;
    lastError_.clear();

    handle_ = dlopen(path_.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle_) {
        const char* err = dlerror();
        lastError_ = err ? err : "dlopen failed";
        return false;
    }

    dlerror(); // clear stale error
    auto* rawSym = dlsym(handle_, "clap_entry");
    const char* symErr = dlerror();
    if (symErr || !rawSym) {
        lastError_ = symErr ? symErr : "Missing clap_entry symbol";
        releaseHandleOnly();
        return false;
    }

    entry_ = static_cast<const clap_plugin_entry_t*>(rawSym);
    if (!entry_->init || !entry_->init(path_.c_str())) {
        lastError_ = "clap_entry->init() failed";
        releaseHandleOnly();
        return false;
    }

    if (!entry_->get_factory) {
        lastError_ = "clap_entry->get_factory is null";
        entry_->deinit();
        releaseHandleOnly();
        return false;
    }

    const void* rawFactory = entry_->get_factory(CLAP_PLUGIN_FACTORY_ID);
    factory_ = static_cast<const clap_plugin_factory_t*>(rawFactory);
    if (!factory_) {
        lastError_ = "CLAP_PLUGIN_FACTORY_ID not found";
        entry_->deinit();
        releaseHandleOnly();
        return false;
    }

    return true;
}

void ClapLibrary::close() noexcept {
    if (entry_ && entry_->deinit) entry_->deinit();

    releaseHandleOnly();
}

std::vector<ClapPluginInfo> ClapLibrary::listPlugins() const {
    std::vector<ClapPluginInfo> result;
    if (!factory_ || !factory_->get_plugin_count || !factory_->get_plugin_descriptor) {
        return result;
    }

    const std::uint32_t count = factory_->get_plugin_count(factory_);
    result.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const clap_plugin_descriptor_t* desc = factory_->get_plugin_descriptor(factory_, i);
        if (!desc) continue;

        ClapPluginInfo info;
        if (desc->id) info.id = desc->id;
        if (desc->name) info.name = desc->name;
        if (desc->version) info.version = desc->version;
        if (desc->vendor) info.vendor = desc->vendor;
        if (desc->features != nullptr) {
            for (const char* const* f = desc->features; *f != nullptr; ++f) {
                if (std::strcmp(*f, CLAP_PLUGIN_FEATURE_AUDIO_EFFECT) == 0) info.audioEffect = true;
            }
        }
        result.push_back(std::move(info));
    }
    return result;
}

ClapPluginInstance ClapLibrary::createInstance(const std::string& pluginId) {
    if (!isOpen() || !factory_) {
        return ClapPluginInstance(nullptr, nullptr, nullptr, pluginId);
    }

    // Transfer ownership of the dlopen handle & initialized entry to the instance
    // so the shared library stays loaded for the lifetime of the plugin instance.
    void* ownedHandle = std::exchange(handle_, nullptr);
    const clap_plugin_entry_t* ownedEntry = std::exchange(entry_, nullptr);
    const clap_plugin_factory_t* ownedFactory = std::exchange(factory_, nullptr);

    return ClapPluginInstance(ownedHandle, ownedEntry, ownedFactory, pluginId);
}

std::unique_ptr<ClapPluginInstance> ClapLibrary::createInstanceInPlace(const std::string& pluginId) {
    if (!isOpen() || !factory_) {
        return std::make_unique<ClapPluginInstance>(nullptr, nullptr, nullptr, pluginId);
    }
    void* ownedHandle = std::exchange(handle_, nullptr);
    const clap_plugin_entry_t* ownedEntry = std::exchange(entry_, nullptr);
    const clap_plugin_factory_t* ownedFactory = std::exchange(factory_, nullptr);
    return std::make_unique<ClapPluginInstance>(ownedHandle, ownedEntry, ownedFactory, pluginId);
}

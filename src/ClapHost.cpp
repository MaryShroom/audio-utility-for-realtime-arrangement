#include "ClapHost.hpp"

#include <dlfcn.h>

#include <algorithm>
#include <utility>
#include <cmath>
#include <cstring>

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

bool ClapPluginInstance::outEventsTryPush(
    const clap_output_events_t* /*list*/,
    const clap_event_header_t* /*event*/
) noexcept {
    return false;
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
    }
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
}

ClapPluginInstance& ClapPluginInstance::operator=(ClapPluginInstance&& other) noexcept {
    if (this != &other) {
        release();
        dlHandle_ = std::exchange(other.dlHandle_, nullptr);
        entry_ = std::exchange(other.entry_, nullptr);
        factory_ = std::exchange(other.factory_, nullptr);
        plugin_ = std::exchange(other.plugin_, nullptr);
        latencyExt_ = std::exchange(other.latencyExt_, nullptr);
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
    }
    return *this;
}

void ClapPluginInstance::release() noexcept {
    stopProcessing();
    deactivate();
    if (plugin_) {
        if (plugin_->destroy) {
            plugin_->destroy(plugin_);
        }
        plugin_ = nullptr;
    }
    latencyExt_ = nullptr;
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
    if (separateInput_) {
        inScratchL_.assign(safeMax, 0.0f);
        inScratchR_.assign(safeMax, 0.0f);
    }
    return true;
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
    if (plugin_->start_processing && !plugin_->start_processing(plugin_)) {
        lastError_ = "CLAP plugin start_processing() failed";
        return false;
    }
    processing_ = true;
    return true;
}

void ClapPluginInstance::stopProcessing() noexcept {
    if (plugin_ && processing_ && plugin_->stop_processing) {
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

    if (separateInput_ && n <= inScratchL_.size() && n <= inScratchR_.size()) {
        std::copy_n(left.data(), n, inScratchL_.data());
        std::copy_n(right.data(), n, inScratchR_.data());
        inputChannelPtrs_[0] = inScratchL_.data();
        inputChannelPtrs_[1] = inScratchR_.data();
    } else {
        inputChannelPtrs_[0] = left.data();
        inputChannelPtrs_[1] = right.data();
    }
    outputChannelPtrs_[0] = left.data();
    outputChannelPtrs_[1] = right.data();
    inputBuffer_.data32 = inputChannelPtrs_.data();
    outputBuffer_.data32 = outputChannelPtrs_.data();

    clap_process_t proc{};
    proc.steady_time = steadyTimeSamples;
    proc.frames_count = static_cast<std::uint32_t>(n);
    proc.transport = transportPtr;
    proc.audio_inputs = &inputBuffer_;
    proc.audio_outputs = &outputBuffer_;
    proc.audio_inputs_count = 1;
    proc.audio_outputs_count = 1;
    proc.in_events = &inEvents_;
    proc.out_events = &outEvents_;

    const clap_process_status status = plugin_->process(plugin_, &proc);
    return status != CLAP_PROCESS_ERROR;
}

const void* ClapPluginInstance::hostGetExtension(
    const clap_host_t* /*host*/,
    const char* /*extensionId*/
) noexcept {
    return nullptr;
}

void ClapPluginInstance::hostRequestRestart(const clap_host_t* /*host*/) noexcept {}
void ClapPluginInstance::hostRequestProcess(const clap_host_t* /*host*/) noexcept {}
void ClapPluginInstance::hostRequestCallback(const clap_host_t* /*host*/) noexcept {}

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

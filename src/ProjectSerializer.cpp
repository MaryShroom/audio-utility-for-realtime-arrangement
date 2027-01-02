#include "ProjectSerializer.hpp"
#include "Json.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <utility>

namespace fs = std::filesystem;

namespace {

const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64Encode(const std::vector<std::uint8_t>& in) {
    std::string out;
    out.reserve((in.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < in.size(); i += 3) {
        const std::uint32_t b0 = in[i];
        const std::uint32_t b1 = i + 1 < in.size() ? in[i + 1] : 0u;
        const std::uint32_t b2 = i + 2 < in.size() ? in[i + 2] : 0u;
        const std::uint32_t v = (b0 << 16) | (b1 << 8) | b2;
        out.push_back(kB64[(v >> 18) & 63]);
        out.push_back(kB64[(v >> 12) & 63]);
        out.push_back(i + 1 < in.size() ? kB64[(v >> 6) & 63] : '=');
        out.push_back(i + 2 < in.size() ? kB64[v & 63] : '=');
    }
    return out;
}

// Bad characters end the decoding (what was read so far is returned).
std::vector<std::uint8_t> base64Decode(const std::string& in) {
    std::vector<std::uint8_t> out;
    std::uint32_t acc = 0;
    int bits = 0;
    for (const char c : in) {
        const char* p = c != '\0' ? std::strchr(kB64, c) : nullptr;
        if (p == nullptr) break;   // '=' or junk
        acc = (acc << 6) | static_cast<std::uint32_t>(p - kB64);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<std::uint8_t>((acc >> bits) & 0xFF));
        }
    }
    return out;
}

std::string fadeCurveToString(FadeCurve curve) noexcept {
    switch (curve) {
        case FadeCurve::Linear: return "Linear";
        case FadeCurve::Cosine: return "Cosine";
    }
    return "Cosine";
}

FadeCurve fadeCurveFromString(std::string_view s) noexcept {
    if (s == "Linear" || s == "linear") return FadeCurve::Linear;

    return FadeCurve::Cosine;
}

constexpr std::size_t kMaxProjectFileBytes = 64u * 1024u * 1024u; // 64 MiB guard

bool readAllBytes(const fs::path& path, std::string& out) {
    std::error_code ec;
    const auto sz = fs::file_size(path, ec);
    if (ec || sz > kMaxProjectFileBytes) return false;

    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) return false;

    out.resize(static_cast<std::size_t>(sz));
    if (sz > 0) {
        in.read(out.data(), static_cast<std::streamsize>(sz));
        if (!in.good() && !in.eof()) return false;
    }
    return !in.bad();
}

bool writeAllBytesAtomic(const fs::path& targetPath, const std::string& content) {
    const fs::path tmpPath = targetPath.string() + ".tmp";
    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;

        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        out.close();   // flushes: a full disk often shows only here
        if (!out) {
            std::error_code ec;
            fs::remove(tmpPath, ec);
            return false;
        }
    }

    std::error_code ec;
    fs::rename(tmpPath, targetPath, ec);
    if (ec) {
        fs::remove(tmpPath, ec);
        return false;
    }
    return true;
}

fs::path resolveWavPath(const fs::path& projectFilePath, const std::string& rawPath) {
    const fs::path p(rawPath);
    if (p.is_absolute()) return p;

    const fs::path baseDir = projectFilePath.parent_path();
    if (!baseDir.empty()) {
        const fs::path relativeToProject = baseDir / p;
        if (fs::exists(relativeToProject)) return relativeToProject;
    }
    return p;
}

const JsonValue* getField(const JsonValue& obj, std::string_view key) noexcept {
    return obj.find(key);
}

std::optional<double> getNumberField(const JsonValue& obj, std::string_view key) noexcept {
    const JsonValue* v = obj.find(key);
    if (v == nullptr || !v->isNumber()) return std::nullopt;

    const double d = *v->asNumber();
    if (!std::isfinite(d)) return std::nullopt;

    return d;
}

std::optional<std::size_t> getSizeTField(const JsonValue& obj, std::string_view key) noexcept {
    const auto d = getNumberField(obj, key);
    if (!d || *d < 0.0) return std::nullopt;

    return static_cast<std::size_t>(*d);
}

std::optional<int> getIntField(const JsonValue& obj, std::string_view key) noexcept {
    const auto d = getNumberField(obj, key);
    if (!d) return std::nullopt;

    return static_cast<int>(*d);
}

// Beat positions from a file are kept within a sane range (a hand-edited 1e300 must not reach the UI).
constexpr double kMaxBeatValue = 1.0e6;
double clampBeats(double v) noexcept { return std::clamp(v, 0.0, kMaxBeatValue); }

std::optional<std::string> getStringField(const JsonValue& obj, std::string_view key) {
    const JsonValue* v = obj.find(key);
    if (v == nullptr || !v->isString()) return std::nullopt;

    return *v->asString();
}

std::optional<bool> getBoolField(const JsonValue& obj, std::string_view key) noexcept {
    const JsonValue* v = obj.find(key);
    if (v == nullptr || !v->isBool()) return std::nullopt;

    return *v->asBool();
}

const char* waveformName(SynthWaveform w) noexcept {
    switch (w) {
        case SynthWaveform::Sine: return "sine";
        case SynthWaveform::Sawtooth: return "saw";
        case SynthWaveform::Square: return "square";
        case SynthWaveform::Triangle: return "triangle";
    }
    return "saw";
}

JsonValue serializeSynth(const SynthSettings& s) {
    JsonValue::Object obj;
    obj.emplace("wave", JsonValue(std::string(waveformName(s.wave))));
    obj.emplace("attack", JsonValue(static_cast<double>(s.attack)));
    obj.emplace("decay", JsonValue(static_cast<double>(s.decay)));
    obj.emplace("sustain", JsonValue(static_cast<double>(s.sustain)));
    obj.emplace("release", JsonValue(static_cast<double>(s.release)));
    return JsonValue(std::move(obj));
}

JsonValue serializeInput(const TrackInput& in, bool isMidi) {
    JsonValue::Object obj;
    if (isMidi) {
        obj.emplace("midiSource", JsonValue(in.midiSource));
        obj.emplace("midiChannel", JsonValue(in.midiChannel));
    } else {
        obj.emplace("audio", JsonValue(in.audio));
        if (!in.audioDevice.empty()) obj.emplace("device", JsonValue(in.audioDevice));
        if (in.monitor) obj.emplace("monitor", JsonValue(true));
        if (in.recordOffsetMs >= 0) obj.emplace("offsetMs", JsonValue(in.recordOffsetMs));
    }
    return JsonValue(std::move(obj));
}

JsonValue serializeSends(const std::vector<ProjectSendSlot>& sends) {
    JsonValue::Array arr;
    arr.reserve(sends.size());
    for (const auto& slot : sends) {
        JsonValue::Object obj;
        obj.emplace("busIndex", JsonValue(slot.busIndex));
        obj.emplace("level", JsonValue(static_cast<double>(std::max(0.0f, slot.level))));
        obj.emplace("enabled", JsonValue(slot.enabled));
        obj.emplace("preFader", JsonValue(slot.preFader));
        arr.emplace_back(std::move(obj));
    }
    return JsonValue(std::move(arr));
}

JsonValue serializeEffects(const std::vector<ProjectEffect>& fx) {
    JsonValue::Array arr;
    arr.reserve(fx.size());
    for (const auto& e : fx) {
        JsonValue::Object obj;
        obj.emplace("slot", JsonValue(static_cast<double>(e.slot)));
        obj.emplace("type", JsonValue(e.type));
        obj.emplace("bypass", JsonValue(e.bypass));
        if (e.sidechain >= 0) obj.emplace("sidechain", JsonValue(static_cast<double>(e.sidechain)));   // optional
        JsonValue::Object params;
        for (const auto& [name, value] : e.params) params.emplace(name, JsonValue(static_cast<double>(value)));
        obj.emplace("params", JsonValue(std::move(params)));
        if (e.type == "clap") {
            JsonValue::Object plugin;
            plugin.emplace("path", JsonValue(e.pluginPath));
            plugin.emplace("id", JsonValue(e.pluginId));
            plugin.emplace("name", JsonValue(e.pluginName));
            if (!e.pluginState.empty()) plugin.emplace("state", JsonValue(base64Encode(e.pluginState)));
            obj.emplace("plugin", JsonValue(std::move(plugin)));
        }
        arr.emplace_back(std::move(obj));
    }
    return JsonValue(std::move(arr));
}

std::vector<ProjectEffect> parseEffects(const JsonValue& owner) {
    std::vector<ProjectEffect> out;
    const JsonValue* arr = getField(owner, "fx");
    if (arr == nullptr || !arr->isArray()) return out;
    for (const JsonValue& eVal : *arr->asArray()) {
        if (!eVal.isObject()) continue;
        ProjectEffect e;
        e.type = getStringField(eVal, "type").value_or("");
        if (e.type.empty()) continue;
        e.slot = std::min<std::size_t>(getSizeTField(eVal, "slot").value_or(0), 63);   // the loader checks the real limit
        e.bypass = getBoolField(eVal, "bypass").value_or(false);
        e.sidechain = std::clamp(getIntField(eVal, "sidechain").value_or(-1), -1, 1023);
        if (const JsonValue* pv = getField(eVal, "params"); pv != nullptr && pv->isObject()) {
            for (const auto& [name, value] : *pv->asObject()) {
                if (value.isNumber()) e.params.emplace_back(name, static_cast<float>(*value.asNumber()));
            }
        }
        if (const JsonValue* pl = getField(eVal, "plugin"); pl != nullptr && pl->isObject()) {
            e.pluginPath = getStringField(*pl, "path").value_or("");
            e.pluginId = getStringField(*pl, "id").value_or("");
            e.pluginName = getStringField(*pl, "name").value_or("");
            e.pluginState = base64Decode(getStringField(*pl, "state").value_or(""));
        }
        if (e.type == "clap" && e.pluginId.empty()) continue;   // nothing to load
        out.push_back(std::move(e));
    }
    return out;
}

JsonValue serializeAutomationPoints(const std::vector<AutomationPoint>& points) {
    JsonValue::Array pts;
    pts.reserve(points.size());
    for (const auto& pt : points) {
        JsonValue::Object ptObj;
        ptObj.emplace("beat", JsonValue(pt.beat));
        ptObj.emplace("value", JsonValue(static_cast<double>(pt.value)));
        if (pt.shape != AutomationShape::Linear) ptObj.emplace("shape", JsonValue(std::string(automationShapeName(pt.shape))));
        if (pt.tension != 0.0f) ptObj.emplace("tension", JsonValue(static_cast<double>(pt.tension)));
        pts.emplace_back(std::move(ptObj));
    }
    return JsonValue(std::move(pts));
}

JsonValue serializeAutomationLanes(const std::vector<AutomationLane>& lanes) {
    JsonValue::Array arr;
    arr.reserve(lanes.size());
    for (const auto& lane : lanes) {
        JsonValue::Object obj;
        obj.emplace("targetParam", JsonValue(lane.targetParam()));
        obj.emplace("defaultValue", JsonValue(static_cast<double>(lane.defaultValue())));

        obj.emplace("points", serializeAutomationPoints(lane.points()));
        if (!lane.items().empty()) {
            // Items (see AutomationItem): the patterns they play and where. Missing in older files.
            JsonValue::Array patterns;
            for (const AutomationPattern& p : lane.patterns()) {
                JsonValue::Object po;
                po.emplace("id", JsonValue(static_cast<double>(p.id)));
                po.emplace("length", JsonValue(p.length));
                po.emplace("points", serializeAutomationPoints(p.points));
                patterns.emplace_back(std::move(po));
            }
            obj.emplace("patterns", JsonValue(std::move(patterns)));
            JsonValue::Array items;
            for (const AutomationItem& it : lane.items()) {
                JsonValue::Object io;
                io.emplace("pattern", JsonValue(static_cast<double>(it.pattern)));
                io.emplace("start", JsonValue(it.start));
                io.emplace("length", JsonValue(it.length));
                items.emplace_back(std::move(io));
            }
            obj.emplace("items", JsonValue(std::move(items)));
        }
        arr.emplace_back(std::move(obj));
    }
    return JsonValue(std::move(arr));
}

JsonValue serializeReturnBuses(const std::vector<ProjectReturnBus>& buses) {
    JsonValue::Array arr;
    arr.reserve(buses.size());
    for (const auto& bus : buses) {
        JsonValue::Object obj;
        obj.emplace("gain", JsonValue(static_cast<double>(std::max(0.0f, bus.gain))));
        obj.emplace("pan", JsonValue(static_cast<double>(std::clamp(bus.pan, -1.0f, 1.0f))));
        obj.emplace("mute", JsonValue(bus.mute));
        if (!bus.name.empty()) obj.emplace("name", JsonValue(bus.name));   // old files have none
        if (!bus.fx.empty()) obj.emplace("fx", serializeEffects(bus.fx));
        if (bus.automationOpen) obj.emplace("automationOpen", JsonValue(true));
        if (!bus.automationLanes.empty()) obj.emplace("automationLanes", serializeAutomationLanes(bus.automationLanes));
        arr.emplace_back(std::move(obj));
    }
    return JsonValue(std::move(arr));
}

JsonValue serializeTransport(const ProjectTransportData& t) {
    JsonValue::Object obj;
    obj.emplace("bpm", JsonValue(t.bpm));
    obj.emplace("timeSignatureNumerator", JsonValue(t.timeSignatureNumerator));
    obj.emplace("timeSignatureDenominator", JsonValue(t.timeSignatureDenominator));
    obj.emplace("ppq", JsonValue(t.ppq));
    obj.emplace("sampleRate", JsonValue(static_cast<std::size_t>(t.sampleRate)));
    return JsonValue(std::move(obj));
}

JsonValue serializeAudioSources(const std::vector<ProjectAudioSource>& sources) {
    JsonValue::Array arr;
    arr.reserve(sources.size());
    for (const auto& src : sources) {
        JsonValue::Object obj;
        obj.emplace("id", JsonValue(src.id));
        obj.emplace("wavPath", JsonValue(src.wavPath));
        arr.emplace_back(std::move(obj));
    }
    return JsonValue(std::move(arr));
}

JsonValue serializeClips(const std::vector<ProjectAudioClip>& clips) {
    JsonValue::Array arr;
    arr.reserve(clips.size());
    for (const auto& c : clips) {
        JsonValue::Object obj;
        obj.emplace("sourceId", JsonValue(c.sourceId));
        obj.emplace("timelineStartFrame", JsonValue(c.timelineStartFrame));
        obj.emplace("sourceOffsetFrame", JsonValue(c.sourceOffsetFrame));
        obj.emplace("lengthFrames", JsonValue(c.lengthFrames));
        obj.emplace("fadeInFrames", JsonValue(c.fadeInFrames));
        obj.emplace("fadeOutFrames", JsonValue(c.fadeOutFrames));
        obj.emplace("fadeCurve", JsonValue(fadeCurveToString(c.fadeCurve)));
        if (c.gain != 1.0f) obj.emplace("gain", JsonValue(static_cast<double>(c.gain)));   // only when it is not the default
        arr.emplace_back(std::move(obj));
    }
    return JsonValue(std::move(arr));
}

JsonValue serializeMidiInstances(const std::vector<ProjectMidiInstance>& instances) {
    JsonValue::Array arr;
    arr.reserve(instances.size());
    for (const auto& in : instances) {
        JsonValue::Object obj;
        obj.emplace("pattern", JsonValue(in.pattern));
        obj.emplace("startBeat", JsonValue(in.startBeat));
        obj.emplace("lengthBeats", JsonValue(in.lengthBeats));
        obj.emplace("offsetBeats", JsonValue(in.offsetBeats));
        if (in.transpose != 0) obj.emplace("transpose", JsonValue(in.transpose));   // optional: older files have none
        arr.emplace_back(std::move(obj));
    }
    return JsonValue(std::move(arr));
}

JsonValue serializeNotes(const std::vector<ProjectMidiNote>& notes) {
    JsonValue::Array arr;
    arr.reserve(notes.size());
    for (const auto& n : notes) {
        JsonValue::Object obj;
        obj.emplace("pitch", JsonValue(n.pitch));
        obj.emplace("velocity", JsonValue(n.velocity));
        obj.emplace("channel", JsonValue(n.channel));
        obj.emplace("startBeat", JsonValue(n.startBeat));
        obj.emplace("durationBeats", JsonValue(n.durationBeats));
        arr.emplace_back(std::move(obj));
    }
    return JsonValue(std::move(arr));
}

JsonValue serializePatterns(const std::vector<ProjectMidiPattern>& patterns) {
    JsonValue::Array arr;
    arr.reserve(patterns.size());
    for (const auto& p : patterns) {
        JsonValue::Object obj;
        obj.emplace("name", JsonValue(p.name));
        obj.emplace("notes", serializeNotes(p.notes));
        arr.emplace_back(std::move(obj));
    }
    return JsonValue(std::move(arr));
}

JsonValue serializeLoop(const ProjectLoopData& l) {
    JsonValue::Object obj;
    obj.emplace("has", JsonValue(l.has));
    obj.emplace("on", JsonValue(l.on));
    obj.emplace("startBeat", JsonValue(l.startBeat));
    obj.emplace("endBeat", JsonValue(l.endBeat));
    return JsonValue(std::move(obj));
}

JsonValue serializeTracks(const std::vector<ProjectTrack>& tracks) {
    JsonValue::Array arr;
    arr.reserve(tracks.size());
    for (const auto& tr : tracks) {
        JsonValue::Object obj;
        obj.emplace("name", JsonValue(tr.name));
        obj.emplace("gain", JsonValue(static_cast<double>(tr.gain)));
        obj.emplace("pan", JsonValue(static_cast<double>(tr.pan)));
        obj.emplace("mute", JsonValue(tr.mute));
        obj.emplace("solo", JsonValue(tr.solo));
        obj.emplace("kind", JsonValue(std::string(tr.isMidi ? "midi" : "audio")));
        obj.emplace("colour", JsonValue(static_cast<int>(tr.colour)));
        if (tr.collapsed) obj.emplace("collapsed", JsonValue(true));
        if (tr.automationOpen) obj.emplace("automationOpen", JsonValue(true));
        if (tr.laneHeight > 0.0f) obj.emplace("laneHeight", JsonValue(static_cast<double>(tr.laneHeight)));
        obj.emplace("clips", serializeClips(tr.clips));
        if (tr.isMidi) obj.emplace("midiInstances", serializeMidiInstances(tr.midiInstances));
        if (tr.isMidi && tr.synth != SynthSettings{}) obj.emplace("synth", serializeSynth(tr.synth));
        if (tr.input != TrackInput{}) obj.emplace("input", serializeInput(tr.input, tr.isMidi));
        obj.emplace("automationLanes", serializeAutomationLanes(tr.automationLanes));
        obj.emplace("sends", serializeSends(tr.sends));
        if (!tr.fx.empty()) obj.emplace("fx", serializeEffects(tr.fx));

        arr.emplace_back(std::move(obj));
    }
    return JsonValue(std::move(arr));
}

JsonValue serializeMidiClips(const std::vector<ProjectMidiClip>& midiClips) {
    JsonValue::Array arr;
    arr.reserve(midiClips.size());
    for (const auto& mc : midiClips) {
        JsonValue::Object obj;
        obj.emplace("name", JsonValue(mc.name));
        obj.emplace("startBeat", JsonValue(mc.startBeat));
        obj.emplace("lengthBeats", JsonValue(mc.lengthBeats));

        JsonValue::Array notesArr;
        notesArr.reserve(mc.notes.size());
        for (const auto& n : mc.notes) {
            JsonValue::Object nObj;
            nObj.emplace("pitch", JsonValue(n.pitch));
            nObj.emplace("velocity", JsonValue(n.velocity));
            nObj.emplace("channel", JsonValue(n.channel));
            nObj.emplace("startBeat", JsonValue(n.startBeat));
            nObj.emplace("durationBeats", JsonValue(n.durationBeats));
            notesArr.emplace_back(std::move(nObj));
        }
        obj.emplace("notes", JsonValue(std::move(notesArr)));
        arr.emplace_back(std::move(obj));
    }
    return JsonValue(std::move(arr));
}

} // namespace

std::string projectToJson(const ProjectSession& session) {
    JsonValue::Object root;
    root.emplace("formatVersion", JsonValue(ProjectSession::kFormatVersion));   // always written in the current format
    root.emplace("projectName", JsonValue(session.projectName));
    root.emplace("transport", serializeTransport(session.transport));
    root.emplace("audioSources", serializeAudioSources(session.audioSources));
    root.emplace("tracks", serializeTracks(session.tracks));
    root.emplace("patterns", serializePatterns(session.patterns));
    root.emplace("loop", serializeLoop(session.loop));
    if (session.autoRecord) root.emplace("autoRecord", JsonValue(true));
    root.emplace("midiClips", serializeMidiClips(session.midiClips));
    root.emplace("returnBuses", serializeReturnBuses(session.returnBuses));
    if (!session.master.automationLanes.empty() || session.master.automationOpen) {   // (only when it has something)
        JsonValue::Object m;
        if (session.master.automationOpen) m.emplace("automationOpen", JsonValue(true));
        if (!session.master.automationLanes.empty()) m.emplace("automationLanes", serializeAutomationLanes(session.master.automationLanes));
        root.emplace("master", JsonValue(std::move(m)));
    }
    return stringifyJson(JsonValue(std::move(root)), 2);
}

ProjectSaveResult saveProjectToFile(const ProjectSession& session, const std::string& filePath) {
    if (filePath.empty())
        return ProjectSaveResult{.ok = false, .error = "Project file path is empty"};

    if (!writeAllBytesAtomic(fs::path(filePath), projectToJson(session)))
        return ProjectSaveResult{.ok = false, .error = "Failed to write project file atomically"};

    return ProjectSaveResult{.ok = true, .error = {}};
}

ProjectLoadResult loadProjectFromFile(
    const std::string& filePath,
    std::optional<unsigned int> overrideSampleRate,
    const AudioSourceLoader& loader
) {
    const fs::path projectPath(filePath);
    std::string rawJson;
    if (!readAllBytes(projectPath, rawJson))
        return ProjectLoadResult{.session = std::nullopt, .error = "Failed to open project file"};


    const JsonParseResult parsed = parseJson(rawJson);
    if (!parsed || !parsed.root || !parsed.root->isObject()) {
        return ProjectLoadResult{
            .session = std::nullopt,
            .error = "JSON parse error at " + std::to_string(parsed.line) + ":" +
                     std::to_string(parsed.column) + " -> " + parsed.error
        };
    }

    const JsonValue& root = *parsed.root;
    ProjectSession out;

    if (const auto ver = getIntField(root, "formatVersion")) {
        if (*ver <= 0 || *ver > ProjectSession::kFormatVersion) {
            return ProjectLoadResult{
                .session = std::nullopt,
                .error = "Unsupported project formatVersion: " + std::to_string(*ver)
            };
        }
        out.formatVersion = *ver;
    }

    if (const auto name = getStringField(root, "projectName"))
        out.projectName = *name;


    if (const JsonValue* tObj = getField(root, "transport"); tObj && tObj->isObject()) {
        if (const auto bpm = getNumberField(*tObj, "bpm"); bpm && *bpm > 0.0)
            out.transport.bpm = *bpm;
        if (const auto num = getIntField(*tObj, "timeSignatureNumerator"); num && *num > 0)
            out.transport.timeSignatureNumerator = *num;
        if (const auto den = getIntField(*tObj, "timeSignatureDenominator"); den && *den > 0)
            out.transport.timeSignatureDenominator = *den;
        if (const auto ppq = getIntField(*tObj, "ppq"); ppq && *ppq > 0)
            out.transport.ppq = *ppq;
        if (const auto sr = getSizeTField(*tObj, "sampleRate"); sr && *sr > 0)
            out.transport.sampleRate = static_cast<unsigned int>(*sr);
    }

    const unsigned int savedSampleRate = out.transport.sampleRate;   // the rate the file's frame numbers are in
    // The "automationLanes" of a track or a return bus. Format 3 stores "beat"; older files stored "frame" at
    // the file's sample rate and tempo: converted here (the tempo is read before the tracks).
    const auto parseLanes = [&](const JsonValue& owner) {
        std::vector<AutomationLane> lanes;
        const JsonValue* lanesArr = getField(owner, "automationLanes");
        if (lanesArr == nullptr || !lanesArr->isArray()) return lanes;
        for (const JsonValue& lVal : *lanesArr->asArray()) {
            if (!lVal.isObject()) continue;

            const std::string param = getStringField(lVal, "targetParam").value_or("");
            const float defVal = static_cast<float>(getNumberField(lVal, "defaultValue").value_or(1.0));
            AutomationLane lane(param, defVal);

            if (const JsonValue* ptsArr = getField(lVal, "points"); ptsArr && ptsArr->isArray()) {
                for (const JsonValue& pVal : *ptsArr->asArray()) {
                    if (!pVal.isObject()) continue;

                    const auto val = getNumberField(pVal, "value");
                    if (!val) continue;
                    if (const auto beat = getNumberField(pVal, "beat")) {
                        // "shape" is missing in older files and when it is Linear
                        const AutomationShape shape = automationShapeFromName(getStringField(pVal, "shape").value_or(""));
                        lane.addOrSetPoint(*beat, static_cast<float>(*val), shape);
                        // "tension" is missing in older files and when it is 0
                        if (const auto tension = getNumberField(pVal, "tension"); tension && !lane.points().empty()) {
                            for (std::size_t k = 0; k < lane.points().size(); ++k) {
                                if (lane.points()[k].beat == std::max(0.0, *beat)) lane.setTension(k, static_cast<float>(*tension));
                            }
                        }
                    } else if (const auto frame = getSizeTField(pVal, "frame")) {
                        const double framesPerBeat = static_cast<double>(savedSampleRate) * 60.0 / out.transport.bpm;
                        lane.addOrSetPoint(static_cast<double>(*frame) / framesPerBeat, static_cast<float>(*val));
                    }
                }
            }
            // Items: "patterns" (id, length, points in the pattern's beats) and "items" (pattern, start, length).
            // An item whose pattern is missing is dropped; both are missing in older files.
            if (const JsonValue* patArr = getField(lVal, "patterns"); patArr && patArr->isArray()) {
                std::vector<std::pair<std::uint32_t, std::uint32_t>> idMap;   // (id in the file, id in the lane)
                for (const JsonValue& pv : *patArr->asArray()) {
                    if (!pv.isObject()) continue;
                    const auto fileId = getNumberField(pv, "id");
                    const auto length = getNumberField(pv, "length");
                    if (!fileId || !length) continue;
                    AutomationLane tmp;   // (just to sort the points the same way a lane does)
                    if (const JsonValue* pp = getField(pv, "points"); pp && pp->isArray()) {
                        for (const JsonValue& pt : *pp->asArray()) {
                            const auto b = getNumberField(pt, "beat");
                            const auto v = getNumberField(pt, "value");
                            if (!b || !v) continue;
                            tmp.addOrSetPoint(*b, static_cast<float>(*v), automationShapeFromName(getStringField(pt, "shape").value_or("")));
                            if (const auto t = getNumberField(pt, "tension")) {
                                for (std::size_t k = 0; k < tmp.points().size(); ++k) {
                                    if (tmp.points()[k].beat == std::max(0.0, *b)) tmp.setTension(k, static_cast<float>(*t));
                                }
                            }
                        }
                    }
                    const std::uint32_t id = lane.addPattern(*length, tmp.points());
                    if (id != 0) idMap.emplace_back(static_cast<std::uint32_t>(*fileId), id);
                }
                if (const JsonValue* itArr = getField(lVal, "items"); itArr && itArr->isArray()) {
                    for (const JsonValue& iv : *itArr->asArray()) {
                        if (!iv.isObject()) continue;
                        const auto pat = getNumberField(iv, "pattern");
                        const auto start = getNumberField(iv, "start");
                        const auto length = getNumberField(iv, "length");
                        if (!pat || !start || !length) continue;
                        for (const auto& [fileId, laneId] : idMap) {
                            if (fileId == static_cast<std::uint32_t>(*pat)) { lane.addItem(laneId, *start, *length); break; }
                        }
                    }
                }
            }
            lanes.push_back(std::move(lane));
        }
        return lanes;
    };

    const unsigned int targetSampleRate =
        overrideSampleRate.value_or(out.transport.sampleRate);
    out.transport.sampleRate = targetSampleRate;

    std::unordered_map<std::string, std::shared_ptr<const AudioClipData>> loadedSources;
    if (const JsonValue* srcArr = getField(root, "audioSources"); srcArr && srcArr->isArray()) {
        for (const JsonValue& item : *srcArr->asArray()) {
            if (!item.isObject()) continue;

            const auto id = getStringField(item, "id");
            const auto wavPath = getStringField(item, "wavPath");
            if (!id || id->empty() || !wavPath || wavPath->empty()) {
                return ProjectLoadResult{
                    .session = std::nullopt,
                    .error = "Audio source entry missing 'id' or 'wavPath'"
                };
            }

            const fs::path resolved = resolveWavPath(projectPath, *wavPath);
            std::shared_ptr<const AudioClipData> sharedData;
            if (loader) {
                std::string why;
                sharedData = loader(resolved.string(), targetSampleRate, why);
                if (!sharedData) {
                    return ProjectLoadResult{
                        .session = std::nullopt,
                        .error = why.empty() ? "Failed to load WAV audio source: " + resolved.string() : why
                    };
                }
            } else {
                AudioClipData decoded;
                try {
                    decoded = AudioClipData::loadFromWavFile(
                        resolved.string(),
                        std::optional<std::uint32_t>{static_cast<std::uint32_t>(targetSampleRate)}
                    );
                } catch (const std::exception& ex) {
                    return ProjectLoadResult{
                        .session = std::nullopt,
                        .error = "Failed to load WAV audio source '" + resolved.string() + "': " + ex.what()
                    };
                }
                if (decoded.empty()) {
                    return ProjectLoadResult{
                        .session = std::nullopt,
                        .error = "Failed to load WAV audio source: " + resolved.string()
                    };
                }
                sharedData = std::make_shared<const AudioClipData>(std::move(decoded));
            }
            loadedSources[*id] = sharedData;
            out.audioSources.push_back(ProjectAudioSource{
                .id = *id,
                .wavPath = *wavPath,
                .clipData = std::move(sharedData)
            });
        }
    }

    if (const JsonValue* tracksArr = getField(root, "tracks"); tracksArr && tracksArr->isArray()) {
        for (const JsonValue& trVal : *tracksArr->asArray()) {
            if (!trVal.isObject()) continue;

            ProjectTrack track;
            track.name = getStringField(trVal, "name").value_or("Track");
            if (const auto gain = getNumberField(trVal, "gain"))
                track.gain = std::clamp(static_cast<float>(*gain), 0.0f, 4.0f);
            if (const auto pan = getNumberField(trVal, "pan"))
                track.pan = std::clamp(static_cast<float>(*pan), -1.0f, 1.0f);
            if (const auto mute = getBoolField(trVal, "mute")) track.mute = *mute;
            if (const auto solo = getBoolField(trVal, "solo")) track.solo = *solo;
            if (const auto kind = getStringField(trVal, "kind")) track.isMidi = (*kind == "midi");
            if (const auto col = getIntField(trVal, "colour")) track.colour = static_cast<std::uint8_t>(std::clamp(*col, 0, 255));
            if (const auto fold = getBoolField(trVal, "collapsed")) track.collapsed = *fold;
            if (const auto open = getBoolField(trVal, "automationOpen")) track.automationOpen = *open;
            if (const auto lh = getNumberField(trVal, "laneHeight")) track.laneHeight = std::isfinite(*lh) ? static_cast<float>(std::clamp(*lh, 0.0, 1000.0)) : 0.0f;

            if (const JsonValue* synth = getField(trVal, "synth"); synth && synth->isObject() && track.isMidi) {   // optional: older files have none
                SynthSettings ss;
                if (const auto w = getStringField(*synth, "wave")) {
                    if (*w == "sine") ss.wave = SynthWaveform::Sine;
                    else if (*w == "square") ss.wave = SynthWaveform::Square;
                    else if (*w == "triangle") ss.wave = SynthWaveform::Triangle;
                    else ss.wave = SynthWaveform::Sawtooth;
                }
                if (const auto v = getNumberField(*synth, "attack")) ss.attack = static_cast<float>(*v);
                if (const auto v = getNumberField(*synth, "decay")) ss.decay = static_cast<float>(*v);
                if (const auto v = getNumberField(*synth, "sustain")) ss.sustain = static_cast<float>(*v);
                if (const auto v = getNumberField(*synth, "release")) ss.release = static_cast<float>(*v);
                track.synth = ss.sanitized();
            }

            if (const JsonValue* in = getField(trVal, "input"); in && in->isObject()) {   // optional: older files have none
                TrackInput ti;
                if (track.isMidi) {
                    if (const auto src = getStringField(*in, "midiSource")) ti.midiSource = *src;
                    if (const auto ch = getIntField(*in, "midiChannel")) ti.midiChannel = *ch;
                } else {
                    if (const auto a = getIntField(*in, "audio")) ti.audio = *a;
                    if (const auto dev = getStringField(*in, "device")) ti.audioDevice = *dev;
                    ti.monitor = getBoolField(*in, "monitor").value_or(false);
                    if (const auto off = getIntField(*in, "offsetMs")) ti.recordOffsetMs = *off;
                }
                track.input = ti.sanitized();
            }

            if (const JsonValue* instArr = getField(trVal, "midiInstances"); instArr && instArr->isArray()) {
                for (const JsonValue& iVal : *instArr->asArray()) {
                    if (!iVal.isObject()) continue;
                    ProjectMidiInstance in;
                    in.pattern = getSizeTField(iVal, "pattern").value_or(0);
                    in.startBeat = clampBeats(getNumberField(iVal, "startBeat").value_or(0.0));
                    in.lengthBeats = clampBeats(getNumberField(iVal, "lengthBeats").value_or(4.0));
                    in.offsetBeats = clampBeats(getNumberField(iVal, "offsetBeats").value_or(0.0));
                    in.transpose = std::clamp(getIntField(iVal, "transpose").value_or(0), -48, 48);
                    track.midiInstances.push_back(in);
                }
            }

            if (const JsonValue* clipsArr = getField(trVal, "clips"); clipsArr && clipsArr->isArray()) {
                for (const JsonValue& cVal : *clipsArr->asArray()) {
                    if (!cVal.isObject()) continue;

                    const auto srcId = getStringField(cVal, "sourceId");
                    if (!srcId || !loadedSources.contains(*srcId)) {
                        return ProjectLoadResult{
                            .session = std::nullopt,
                            .error = "Clip references unknown sourceId: " + srcId.value_or("<missing>")
                        };
                    }

                    ProjectAudioClip clip;
                    clip.sourceId = *srcId;
                    clip.timelineStartFrame = getSizeTField(cVal, "timelineStartFrame").value_or(0);
                    clip.sourceOffsetFrame = getSizeTField(cVal, "sourceOffsetFrame").value_or(0);
                    clip.lengthFrames = getSizeTField(cVal, "lengthFrames").value_or(0);
                    clip.fadeInFrames = getSizeTField(cVal, "fadeInFrames").value_or(0);
                    clip.fadeOutFrames = getSizeTField(cVal, "fadeOutFrames").value_or(0);
                    if (const auto curveStr = getStringField(cVal, "fadeCurve")) {
                        clip.fadeCurve = fadeCurveFromString(*curveStr);
                    }
                    if (const auto g = getNumberField(cVal, "gain"); g && std::isfinite(*g)) {
                        clip.gain = static_cast<float>(std::clamp(*g, 0.0, static_cast<double>(AudioClip::kMaxGain)));
                    }
                    track.clips.push_back(std::move(clip));
                }
            }

            track.automationLanes = parseLanes(trVal);

            if (const JsonValue* sendsArr = getField(trVal, "sends"); sendsArr && sendsArr->isArray()) {
                for (const JsonValue& sVal : *sendsArr->asArray()) {
                    if (!sVal.isObject()) continue;

                    ProjectSendSlot slot;
                    slot.busIndex = getSizeTField(sVal, "busIndex").value_or(0);
                    if (const auto lvl = getNumberField(sVal, "level")) {
                        slot.level = std::max(0.0f, static_cast<float>(*lvl));
                    }
                    if (const auto en = getBoolField(sVal, "enabled")) slot.enabled = *en;
                    if (const auto pre = getBoolField(sVal, "preFader")) slot.preFader = *pre;
                    track.sends.push_back(slot);
                }
            }

            track.fx = parseEffects(trVal);

            out.tracks.push_back(std::move(track));
        }
    }

    if (const JsonValue* midiArr = getField(root, "midiClips"); midiArr && midiArr->isArray()) {
        for (const JsonValue& mcVal : *midiArr->asArray()) {
            if (!mcVal.isObject()) continue;

            ProjectMidiClip mc;
            mc.name = getStringField(mcVal, "name").value_or("MIDI Clip");
            mc.startBeat = getNumberField(mcVal, "startBeat").value_or(0.0);
            mc.lengthBeats = getNumberField(mcVal, "lengthBeats").value_or(4.0);

            if (const JsonValue* notesArr = getField(mcVal, "notes"); notesArr && notesArr->isArray()) {
                for (const JsonValue& nVal : *notesArr->asArray()) {
                    if (!nVal.isObject()) continue;

                    ProjectMidiNote note;
                    note.pitch = std::clamp(getIntField(nVal, "pitch").value_or(60), 0, 127);
                    note.velocity = std::clamp(getIntField(nVal, "velocity").value_or(100), 0, 127);
                    note.channel = std::clamp(getIntField(nVal, "channel").value_or(0), 0, 15);
                    const double rawStart = getNumberField(nVal, "startBeat").value_or(0.0);
                    note.startBeat = std::max(0.0, rawStart);
                    const double rawDur = getNumberField(nVal, "durationBeats").value_or(1.0);
                    note.durationBeats = std::max(0.0, rawDur);
                    mc.notes.push_back(note);
                }
            }

            out.midiClips.push_back(std::move(mc));
        }
    }

    if (const JsonValue* patArr = getField(root, "patterns"); patArr && patArr->isArray()) {
        for (const JsonValue& pVal : *patArr->asArray()) {
            if (!pVal.isObject()) continue;

            ProjectMidiPattern pat;
            pat.name = getStringField(pVal, "name").value_or("Pattern");
            if (const JsonValue* notesArr = getField(pVal, "notes"); notesArr && notesArr->isArray()) {
                for (const JsonValue& nVal : *notesArr->asArray()) {
                    if (!nVal.isObject()) continue;

                    ProjectMidiNote note;
                    note.pitch = std::clamp(getIntField(nVal, "pitch").value_or(60), 0, 127);
                    note.velocity = std::clamp(getIntField(nVal, "velocity").value_or(100), 0, 127);
                    note.channel = std::clamp(getIntField(nVal, "channel").value_or(0), 0, 15);
                    note.startBeat = clampBeats(getNumberField(nVal, "startBeat").value_or(0.0));
                    note.durationBeats = clampBeats(getNumberField(nVal, "durationBeats").value_or(1.0));
                    pat.notes.push_back(note);
                }
            }
            out.patterns.push_back(std::move(pat));
        }
    }

    out.autoRecord = getBoolField(root, "autoRecord").value_or(false);

    if (const JsonValue* lObj = getField(root, "loop"); lObj && lObj->isObject()) {
        out.loop.has = getBoolField(*lObj, "has").value_or(false);
        out.loop.on = getBoolField(*lObj, "on").value_or(false);
        out.loop.startBeat = clampBeats(getNumberField(*lObj, "startBeat").value_or(0.0));
        out.loop.endBeat = clampBeats(getNumberField(*lObj, "endBeat").value_or(0.0));
    }

    if (const JsonValue* busesArr = getField(root, "returnBuses"); busesArr && busesArr->isArray()) {
        for (const JsonValue& bVal : *busesArr->asArray()) {
            if (!bVal.isObject()) continue;

            ProjectReturnBus bus;
            if (const auto g = getNumberField(bVal, "gain")) {
                bus.gain = std::max(0.0f, static_cast<float>(*g));
            }
            if (const auto p = getNumberField(bVal, "pan")) {
                bus.pan = std::clamp(static_cast<float>(*p), -1.0f, 1.0f);
            }
            if (const auto m = getBoolField(bVal, "mute")) bus.mute = *m;
            if (const auto n = getStringField(bVal, "name")) bus.name = *n;
            bus.fx = parseEffects(bVal);
            if (const auto open = getBoolField(bVal, "automationOpen")) bus.automationOpen = *open;
            bus.automationLanes = parseLanes(bVal);
            out.returnBuses.push_back(bus);
        }
    }

    if (const JsonValue* mVal = getField(root, "master"); mVal && mVal->isObject()) {
        if (const auto open = getBoolField(*mVal, "automationOpen")) out.master.automationOpen = *open;
        out.master.automationLanes = parseLanes(*mVal);
    }

    return ProjectLoadResult{.session = std::move(out), .error = {}};
}

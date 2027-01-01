#include "ProjectIO.hpp"

#include "effects/ClapEffect.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <filesystem>
#include <unordered_map>

namespace fs = std::filesystem;

namespace {

// `fileIndex`: a track's place in the file by its mixer index (-1: removed, not saved); the sidechain sources are saved by it.
std::vector<ProjectEffect> captureFx(const FxChain& chain, const std::vector<int>& fileIndex) {
    std::vector<ProjectEffect> out;
    for (std::size_t slot = 0; slot < kMaxFxSlots; ++slot) {
        const AudioEffect* e = chain.at(slot);
        if (e == nullptr) continue;
        ProjectEffect pe;
        pe.slot = slot;
        pe.type = e->typeKey();
        pe.bypass = e->isBypassed();
        {
            const int s = e->sidechainSource();
            pe.sidechain = s >= 0 && static_cast<std::size_t>(s) < fileIndex.size() ? fileIndex[static_cast<std::size_t>(s)] : -1;
        }
        if (const auto* clap = dynamic_cast<const ClapEffect*>(e)) {
            pe.pluginPath = clap->pluginPath();
            pe.pluginId = clap->pluginId();
            pe.pluginName = clap->pluginName();
            pe.pluginState = clap->stateBlob();
        }
        for (std::size_t i = 0; i < e->paramCount(); ++i) pe.params.emplace_back(e->paramInfo(i).name, e->param(i));
        out.push_back(std::move(pe));
    }
    return out;
}

// Replaces a chain by the saved effects. An effect this version does not know is left out.
void applyFx(FxChain& chain, const std::vector<ProjectEffect>& fx) {
    chain.clear();
    for (const ProjectEffect& pe : fx) {
        if (pe.slot >= kMaxFxSlots) continue;
        std::unique_ptr<AudioEffect> e = pe.type == "clap"
            ? std::unique_ptr<AudioEffect>(std::make_unique<ClapEffect>(pe.pluginPath, pe.pluginId, pe.pluginName))
            : makeEffect(pe.type);
        if (!e) continue;
        if (auto* clap = dynamic_cast<ClapEffect*>(e.get()); clap != nullptr && !pe.pluginState.empty()) clap->setState(pe.pluginState);
        for (const auto& [name, value] : pe.params) {
            for (std::size_t i = 0; i < e->paramCount(); ++i) {
                if (name == e->paramInfo(i).name) e->setParam(i, value);
            }
        }
        e->setBypassed(pe.bypass);
        e->setSidechainSource(pe.sidechain);
        (void)chain.insert(pe.slot, std::move(e));   // a second effect for the same slot is dropped
    }
}

} // namespace

std::string AudioPool::normalise(const std::string& path) {
    std::error_code ec;
    const fs::path abs = fs::absolute(fs::path(path), ec);
    if (ec) return path;
    return abs.lexically_normal().string();
}

std::shared_ptr<const AudioClipData> AudioPool::find(const std::string& rawPath) const {
    const std::string path = normalise(rawPath);
    for (const auto& e : entries_) {
        if (e.first == path) return e.second;
    }
    return nullptr;
}

bool AudioPool::precheck(const std::string& rawPath, std::string& error) const {
    const std::string path = normalise(rawPath);
    const std::string name = fs::path(path).filename().string();
    std::error_code ec;
    const std::uintmax_t bytes = fs::file_size(path, ec);
    if (ec) { error = "Can't read " + name; return false; }
    if (bytes > kMaxFileBytes) { error = name + " is too big (over 256 MB)."; return false; }
    if (entries_.size() >= kMaxFiles) { error = "Too many files loaded this session."; return false; }
    return true;
}

std::shared_ptr<const AudioClipData> AudioPool::adoptLoaded(const std::string& rawPath, AudioClipData&& data,
                                                            unsigned int sampleRate, std::string& error) {
    const std::string path = normalise(rawPath);
    const std::string name = fs::path(path).filename().string();
    if (auto have = find(path)) return have;   // another read of the same file got here first
    if (entries_.size() >= kMaxFiles) { error = "Too many files loaded this session."; return nullptr; }
    if (data.empty()) { error = name + " has no audio."; return nullptr; }
    if (data.sampleRate() != sampleRate) {
        error = name + " is " + std::to_string(data.sampleRate()) + " Hz, the project runs at " +
                std::to_string(sampleRate) + " Hz.";
        return nullptr;
    }
    auto shared = std::make_shared<const AudioClipData>(std::move(data));
    entries_.emplace_back(path, shared);
    return shared;
}

std::shared_ptr<const AudioClipData> AudioPool::load(const std::string& rawPath, unsigned int sampleRate,
                                                     std::string& error) {
    if (auto have = find(rawPath)) return have;   // already loaded this session
    if (!precheck(rawPath, error)) return nullptr;
    try {   // (reads the whole file here)
        return adoptLoaded(rawPath, AudioClipData::loadFromWavFile(normalise(rawPath), sampleRate), sampleRate, error);
    } catch (const std::exception&) {
        error = "Could not load " + fs::path(rawPath).filename().string();
        return nullptr;
    }
}

void AudioPool::adopt(const std::string& rawPath, std::shared_ptr<const AudioClipData> data) {
    if (!data) return;
    const std::string path = normalise(rawPath);
    for (const auto& e : entries_) {
        if (e.first == path) return;
    }
    entries_.emplace_back(path, std::move(data));
}

const std::string* AudioPool::pathOf(const AudioClipData* data) const noexcept {
    for (const auto& e : entries_) {
        if (e.second.get() == data) return &e.first;
    }
    return nullptr;
}

namespace {

// How a WAV path is written in the file: relative to the project folder when it lies inside it.
std::string storedPath(const std::string& absolute, const fs::path& projectDir) {
    std::error_code ec;
    const fs::path rel = fs::relative(fs::path(absolute), projectDir, ec);
    if (!ec && !rel.empty() && *rel.begin() != "..") return rel.generic_string();
    return absolute;
}

}  // namespace

ProjectSession captureProject(const Mixer& mixer, const MidiPatternStore& patterns, const Transport& transport,
                              const AudioPool& pool, unsigned int sampleRate, const ProjectLoopData& loop,
                              const std::string& projectName, const std::string& projectDir, std::size_t* skipped) {
    ProjectSession out;
    out.projectName = projectName;
    out.transport.bpm = transport.bpm();
    out.transport.timeSignatureNumerator = transport.timeSignatureNumerator();
    out.transport.timeSignatureDenominator = transport.timeSignatureDenominator();
    out.transport.ppq = transport.ppq();
    out.transport.sampleRate = sampleRate;
    out.loop = loop;

    const fs::path dir = projectDir.empty() ? fs::path(".") : fs::path(projectDir);
    std::size_t skippedCount = 0;

    std::unordered_map<const AudioClipData*, std::string> sourceIds;   // data -> "s0", "s1" ...
    std::unordered_map<std::uint32_t, std::size_t> patternIndex;       // live id -> index in out.patterns

    std::vector<int> fileIndex(mixer.trackCount(), -1);
    {
        int next = 0;
        for (std::size_t i = 0; i < mixer.trackCount(); ++i) {
            if (!mixer.trackAt(i).isRemoved()) fileIndex[i] = next++;
        }
    }

    for (std::size_t i = 0; i < mixer.trackCount(); ++i) {
        const MixerTrack& mt = mixer.trackAt(i);
        if (mt.isRemoved()) continue;

        ProjectTrack pt;
        pt.name = mt.track->name();
        pt.gain = mt.getGain();
        pt.pan = mt.getPan();
        pt.mute = mt.isMuted();
        pt.solo = mt.isSolo();
        pt.colour = mt.colour;
        pt.collapsed = mt.collapsed;
        pt.automationOpen = mt.automationOpen;
        pt.laneHeight = mt.laneHeight;
        pt.isMidi = mt.isMidi();
        if (mt.isMidi()) pt.synth = mt.midi->synthSettings();
        pt.input = mt.input;

        for (const AudioClip& c : mt.track->clips()) {
            const std::string* path = pool.pathOf(c.data);
            if (path == nullptr) { ++skippedCount; continue; }
            auto it = sourceIds.find(c.data);
            if (it == sourceIds.end()) {
                it = sourceIds.emplace(c.data, "s" + std::to_string(sourceIds.size())).first;
                out.audioSources.push_back(ProjectAudioSource{it->second, storedPath(*path, dir), nullptr});
            }
            pt.clips.push_back(ProjectAudioClip{it->second, c.timelineStartFrame, c.sourceOffsetFrame, c.lengthFrames,
                                                c.fadeInFrames, c.fadeOutFrames, c.fadeCurve, c.safeGain()});
        }

        if (mt.isMidi()) {
            for (const MidiClipInstance& in : mt.midi->instances()) {
                if (!patterns.valid(in.patternId)) { ++skippedCount; continue; }
                auto it = patternIndex.find(in.patternId);
                if (it == patternIndex.end()) {
                    ProjectMidiPattern pat;
                    pat.name = patterns.name(in.patternId);
                    for (const MidiNote& n : patterns.pattern(in.patternId).notes()) {
                        pat.notes.push_back(ProjectMidiNote{n.pitch, n.velocity, n.channel, n.startBeat, n.durationBeats});
                    }
                    it = patternIndex.emplace(in.patternId, out.patterns.size()).first;
                    out.patterns.push_back(std::move(pat));
                }
                pt.midiInstances.push_back(ProjectMidiInstance{it->second, in.startBeat, in.lengthBeats, in.offsetBeats, in.transpose});
            }
        }

        for (std::size_t s = 0; s < std::min(mt.sendSlots, kMaxSendsPerTrack); ++s) {   // the slots the user can see
            const SendSlot& slot = mt.sends[s];
            pt.sends.push_back(ProjectSendSlot{slot.busIndex.load(std::memory_order_acquire),
                                               slot.level.load(std::memory_order_acquire),
                                               slot.enabled.load(std::memory_order_acquire),
                                               slot.preFader.load(std::memory_order_acquire)});
        }
        pt.fx = captureFx(mt.fx, fileIndex);
        pt.automationLanes = mt.automation.lanesCopy();
        out.tracks.push_back(std::move(pt));
    }

    // Patterns no clip uses are still in the CLIPS list.
    for (std::uint32_t id = 0; id < patterns.count(); ++id) {
        if (!patterns.valid(id) || patterns.isRemoved(id) || patternIndex.contains(id)) continue;
        ProjectMidiPattern pat;
        pat.name = patterns.name(id);
        for (const MidiNote& n : patterns.pattern(id).notes()) {
            pat.notes.push_back(ProjectMidiNote{n.pitch, n.velocity, n.channel, n.startBeat, n.durationBeats});
        }
        out.patterns.push_back(std::move(pat));
    }

    for (std::size_t b = 0; b < mixer.returnBusCount(); ++b) {
        const ReturnBus& bus = mixer.returnBusAt(b);
        out.returnBuses.push_back(ProjectReturnBus{bus.getGain(), bus.getPan(), bus.isMuted(), mixer.busCustomName(b), captureFx(bus.fx, fileIndex),
                                                  bus.automation.lanesCopy(), bus.automationOpen});
    }
    {
        const ReturnBus& master = mixer.masterStrip();
        out.master.automationLanes = master.automation.lanesCopy();
        out.master.automationOpen = master.automationOpen;
    }

    if (skipped != nullptr) *skipped = skippedCount;
    return out;
}

OpenProjectResult openProject(const std::string& file, Mixer& mixer, MidiPatternStore& patterns, Transport& transport,
                              AudioPool& pool, unsigned int sampleRate, const std::function<void()>& stopEngine,
                              const std::function<void()>& startEngine) {
    OpenProjectResult res;

    // 1. Read the file and its WAVs. Nothing live is touched yet.
    const AudioSourceLoader loader = [&pool](const std::string& path, unsigned int rate, std::string& why) {
        return pool.load(path, rate, why);
    };
    ProjectLoadResult loaded = loadProjectFromFile(file, sampleRate, loader);
    if (!loaded) {
        res.error = loaded.error.empty() ? "Could not open the project." : loaded.error;
        return res;
    }
    const ProjectSession& session = *loaded.session;

    // 2. Check it fits. (WAVs of another sample rate than the device were already refused by the
    // loader, and a project without WAVs does not depend on the rate: its clips are placed in beats.)
    const fs::path fileName = fs::path(file).filename();
    if (session.tracks.size() > kMaxTracks) {
        res.error = fileName.string() + " has " + std::to_string(session.tracks.size()) + " tracks, the limit is " +
                    std::to_string(kMaxTracks) + ".";
        return res;
    }
    if (session.returnBuses.size() > kMaxReturnBuses) {
        res.error = fileName.string() + " has too many return buses.";
        return res;
    }
    if (patterns.count() + session.patterns.size() > kMaxPatterns) {
        res.error = "Not enough room for the MIDI patterns of " + fileName.string() +
                    " (the pattern list only empties when AURA restarts). Restart AURA and open it again.";
        return res;
    }

    // 3. Swap. The audio thread is stopped while the old tracks are freed and the new ones built.
    std::size_t droppedClips = 0, droppedNotes = 0, shortenedClips = 0;
    stopEngine();
    try {
        for (std::size_t i = 0; i < mixer.trackCount(); ++i) mixer.removeTrack(i);
        mixer.purgeRemovedTracks();
        
        // Hide the old project's patterns (the store only grows).
        for (std::uint32_t id = 0; id < patterns.count(); ++id) patterns.setRemoved(id, true);

        // Patterns first: clips point at them by id.
        std::vector<std::uint32_t> patternIds;
        for (const ProjectMidiPattern& pp : session.patterns) {
            const std::uint32_t id = patterns.add(pp.name);
            if (id == kNoPattern) { patternIds.push_back(kNoPattern); continue; }   // cannot happen: checked above
            MidiPattern& pat = patterns.pattern(id);
            for (const ProjectMidiNote& n : pp.notes) {
                if (pat.notes().size() >= kMaxSnapshotNotes) { ++droppedNotes; continue; }
                MidiNote note{};
                note.pitch = static_cast<std::uint8_t>(std::clamp(n.pitch, 0, 127));
                note.velocity = static_cast<std::uint8_t>(std::clamp(n.velocity, 1, 127));
                note.channel = static_cast<std::uint8_t>(std::clamp(n.channel, 0, 15));
                note.startBeat = n.startBeat;
                note.durationBeats = n.durationBeats;
                pat.addNote(note);
            }
            patterns.publish(id);
            patternIds.push_back(id);
        }

        // The file's number of return buses (never fewer than the default four).
        const std::size_t busesInFile = std::clamp(session.returnBuses.size(), kDefaultReturnBuses, kMaxReturnBuses);
        mixer.setReturnBusCount(busesInFile);

        for (const ProjectTrack& pt : session.tracks) {
            MixerTrack& mt = pt.isMidi ? mixer.addMidiTrack(pt.name) : mixer.addTrack(pt.name);
            mt.setGain(pt.gain);
            mt.setPan(pt.pan);
            mt.setMute(pt.mute);
            mt.setSolo(pt.solo);
            mt.colour = pt.colour;
            mt.collapsed = pt.collapsed;
            mt.automationOpen = pt.automationOpen;
            mt.laneHeight = pt.laneHeight;
            if (mt.isMidi()) mt.midi->setSynthSettings(pt.synth);
            mt.input = pt.input;
            applyFx(mt.fx, pt.fx);
            mt.automation.publish(pt.automationLanes);

            mt.sendSlots = std::clamp(pt.sends.size(), kDefaultSendSlots, kMaxSendsPerTrack);
            for (std::size_t s = 0; s < pt.sends.size() && s < kMaxSendsPerTrack; ++s) {
                const ProjectSendSlot& slot = pt.sends[s];
                // A send to a bus this file does not have is kept but switched off.
                const bool busThere = slot.busIndex < busesInFile;
                mt.sends[s].configure(std::min(slot.busIndex, kMaxReturnBuses - 1), slot.level, slot.enabled && busThere,
                                      slot.preFader);
            }

            std::vector<AudioClip> clips;
            for (const ProjectAudioClip& pc : pt.clips) {
                const std::shared_ptr<const AudioClipData> data = session.findAudioSource(pc.sourceId);
                if (!data || pc.sourceOffsetFrame >= data->frameCount()) { ++droppedClips; continue; }
                AudioClip c;
                c.data = data.get();
                c.timelineStartFrame = pc.timelineStartFrame;
                c.sourceOffsetFrame = pc.sourceOffsetFrame;
                // A WAV that got shorter since the project was saved: keep what is left of the clip.
                c.lengthFrames = std::min(pc.lengthFrames, data->frameCount() - pc.sourceOffsetFrame);
                if (c.lengthFrames < pc.lengthFrames) ++shortenedClips;
                c.fadeInFrames = pc.fadeInFrames;
                c.fadeOutFrames = pc.fadeOutFrames;
                c.fadeCurve = pc.fadeCurve;
                c.gain = pc.gain;
                if (c.lengthFrames == 0) { ++droppedClips; continue; }
                clips.push_back(c);
            }
            mt.track->setClips(std::move(clips));

            if (mt.isMidi()) {
                std::vector<MidiClipInstance> instances;
                for (const ProjectMidiInstance& pi : pt.midiInstances) {
                    if (pi.pattern >= patternIds.size() || patternIds[pi.pattern] == kNoPattern) { ++droppedClips; continue; }
                    instances.push_back(MidiClipInstance{patternIds[pi.pattern], pi.startBeat, pi.lengthBeats, pi.offsetBeats, pi.transpose});
                }
                mt.midi->setInstances(std::move(instances));
            }
        }

        for (std::size_t b = 0; b < kMaxReturnBuses; ++b) {   // buses the file does not have go back to their defaults
            ReturnBus& bus = mixer.returnBusAt(b);
            const bool inFile = b < session.returnBuses.size();
            bus.setGain(inFile ? session.returnBuses[b].gain : 1.0f);
            bus.setPan(inFile ? session.returnBuses[b].pan : 0.0f);
            bus.setMute(inFile ? session.returnBuses[b].mute : false);
            mixer.setBusName(b, inFile ? session.returnBuses[b].name : std::string());
            applyFx(bus.fx, inFile ? session.returnBuses[b].fx : std::vector<ProjectEffect>());
            bus.automation.publish(inFile ? session.returnBuses[b].automationLanes : std::vector<AutomationLane>());
            bus.automationOpen = inFile && session.returnBuses[b].automationOpen;
        }
        mixer.masterStrip().automation.publish(session.master.automationLanes);
        mixer.masterStrip().automationOpen = session.master.automationOpen;

        transport.stop();
        transport.seek(0);
        transport.setBpm(session.transport.bpm);
        transport.setTimeSignature(session.transport.timeSignatureNumerator, session.transport.timeSignatureDenominator);
        if (session.transport.ppq > 0) transport.setPpq(session.transport.ppq);
    } catch (const std::exception& e) {
        startEngine();
        res.error = std::string("Opening failed half way: ") + e.what();
        return res;
    }
    startEngine();

    res.ok = true;
    res.loop = session.loop;
    res.autoRecord = session.autoRecord;
    res.name = session.projectName;
    if (droppedClips > 0) res.warning += std::to_string(droppedClips) + " clip(s) skipped. ";
    if (shortenedClips > 0) res.warning += std::to_string(shortenedClips) + " clip(s) shortened (the WAV is shorter now). ";
    if (droppedNotes > 0) res.warning += std::to_string(droppedNotes) + " note(s) over the " +
                                          std::to_string(kMaxSnapshotNotes) + " limit dropped. ";
    return res;
}

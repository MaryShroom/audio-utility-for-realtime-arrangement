// UI entry point: the audio callback and its helpers, then main() with the project state and the frame loop.
#include "AudioEngine.hpp"
#include "AudioLoader.hpp"
#include "RecordSession.hpp"
#include "HeldNotes.hpp"
#include "ProgramCapture.hpp"
#include "Mixer.hpp"
#include "Transport.hpp"
#include "AudioClip.hpp"
#include "AuraVersion.hpp"
#include "MidiClip.hpp"
#include "MidiTrack.hpp"
#include "Metronome.hpp"
#include "AudioDevices.hpp"
#include "MidiPorts.hpp"
#include "MonitorRing.hpp"
#include "UndoStack.hpp"
#include "AutomationRecorder.hpp"
#include "ClipCommands.hpp"
#include "ClapScanner.hpp"
#include "effects/ClapEffect.hpp"
#include "OfflineRenderer.hpp"
#include "ProjectIO.hpp"
#include "TrackCommands.hpp"

#include "ui/FloatResize.hpp"
#include "ui/PianoKeys.hpp"
#include "ui/Layout2D.hpp"
#include "ui/DetachedMixer.hpp"
#include "ui/OsPopupMenu.hpp"
#include "ui/OsWindow.hpp"
#include "ui/PluginWindow.hpp"
#include "ui/UiRenderer.hpp"
#include "ui/UiSnapshot.hpp"
#include "ui/UiWindow.hpp"
#include "ui/TransportIndicator.hpp"
#include "ui/TimelineWidget.hpp"
#include "ui/BottomPanel.hpp"
#include "ui/SidePanel.hpp"
#include "ui/BrowserWidget.hpp"
#include "ui/InspectorWidget.hpp"
#include "ui/FxPanelWidget.hpp"
#include "ui/ProjectDialog.hpp"
#include "ui/PianoRollWidget.hpp"
#include "ui/SettingsDropdown.hpp"
#include "ui/PopupMenu.hpp"
#include "ui/Toast.hpp"
#include "ui/TrackColours.hpp"
#include "ui/TextEdit.hpp"

#include <SDL2/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <vector>
#include <array>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <span>
#include <exception>
#include <string>
#include <cstring>

namespace {

// True when the rig holds a lane with points aimed at `kind` (Gain, Pan or Mute). UI thread; allocates nothing.
bool laneDrives(const AutomationRig& rig, AutomationTarget::Kind kind) noexcept {
    for (const AutomationRig::Entry& e : rig.entries()) {
        if (e.target.kind == kind && !e.lane.empty()) return true;
    }
    return false;
}
bool laneHanded(const AutomationRig& rig, AutomationTarget::Kind kind) noexcept {
    return rig.handOverrides([kind](const AutomationRig::Entry& e) { return e.target.kind == kind && !e.lane.empty(); });
}

void populateSnapshot(
    aura::ui::UiSnapshot& snap,
    const AudioEngine& engine,
    const Mixer& mixer
) noexcept {
    snap = engine.buildUiSnapshot();
    snap.masterGain = engine.masterGain();
    snap.masterGainDriven = laneDrives(mixer.masterStrip().automation, AutomationTarget::Kind::Gain);
    snap.masterGainHand = laneHanded(mixer.masterStrip().automation, AutomationTarget::Kind::Gain);

    const std::size_t count = std::min(mixer.trackCount(), aura::ui::kMaxSnapshotTracks);
    snap.trackCount = count;
    for (std::size_t i = 0; i < count; ++i) {
        const auto& srcTrack = mixer.trackAt(i);
        auto& dstTrack = snap.tracks[i];

        dstTrack.peakLeft = srcTrack.peakLeft();
        dstTrack.peakRight = srcTrack.peakRight();
        dstTrack.gain = srcTrack.getGain();
        dstTrack.gainDb = dstTrack.gain > 1e-6f
            ? 20.0f * std::log10(dstTrack.gain)
            : -60.0f;
        dstTrack.pan = srcTrack.getPan();
        dstTrack.muted = srcTrack.isMuted();
        dstTrack.solo = srcTrack.isSolo();
        dstTrack.colour = srcTrack.colour;
        dstTrack.gainDriven = laneDrives(srcTrack.automation, AutomationTarget::Kind::Gain);
        dstTrack.panDriven = laneDrives(srcTrack.automation, AutomationTarget::Kind::Pan);
        dstTrack.muteDriven = laneDrives(srcTrack.automation, AutomationTarget::Kind::Mute);
        dstTrack.gainHand = laneHanded(srcTrack.automation, AutomationTarget::Kind::Gain);
        dstTrack.panHand = laneHanded(srcTrack.automation, AutomationTarget::Kind::Pan);
        dstTrack.muteHand = laneHanded(srcTrack.automation, AutomationTarget::Kind::Mute);

        if (srcTrack.track != nullptr) {
            aura::ui::copyTrackName(dstTrack, srcTrack.track->name().c_str());
        } else {
            dstTrack.name[0] = '\0';
        }
    }

    const std::size_t busCount = std::min(mixer.returnBusCount(), aura::ui::kMaxSnapshotBuses);
    snap.busCount = busCount;
    for (std::size_t b = 0; b < busCount; ++b) {
        const ReturnBus& src = mixer.returnBusAt(b);
        aura::ui::TrackSnapshot& dst = snap.buses[b];
        dst.isBus = true;
        dst.peakLeft = src.peakLeft();
        dst.peakRight = src.peakRight();
        dst.gain = src.getGain();
        dst.pan = src.getPan();
        dst.muted = src.isMuted();
        dst.solo = false;
        dst.colour = 0;
        dst.gainDriven = laneDrives(src.automation, AutomationTarget::Kind::Gain);
        dst.panDriven = laneDrives(src.automation, AutomationTarget::Kind::Pan);
        dst.muteDriven = laneDrives(src.automation, AutomationTarget::Kind::Mute);
        dst.gainHand = laneHanded(src.automation, AutomationTarget::Kind::Gain);
        dst.panHand = laneHanded(src.automation, AutomationTarget::Kind::Pan);
        dst.muteHand = laneHanded(src.automation, AutomationTarget::Kind::Mute);
        aura::ui::copyTrackName(dst, mixer.busName(b).c_str());
    }
}

// Returns an empty clip instead of throwing, so a missing file does not end the program.
AudioClipData loadClipOrEmpty(const std::string& path) {
    try {
        return AudioClipData::loadFromWavFile(path);
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return {};
    }
}

static constexpr std::size_t kMaxAudioTakes = 8;   // audio tracks that can record at once

struct RtAudioContext {
    Transport* transport{nullptr};
    Mixer* mixer{nullptr};
    Metronome* metronome{nullptr};
    float* scratchL{nullptr};
    float* scratchR{nullptr};
    float* clickScratch{nullptr};
    std::size_t scratchCap{0};
    unsigned int channels{2};
    bool wasPlaying{false};
    std::size_t tailFrames{0};   // how long the effects keep ringing after play stops (frames)
    std::size_t tailLeft{0};
    bool needClean{false};       // stopped (not paused): the next play starts with empty effects
    std::uint32_t flushSeen{0};  // ClapPluginInstance::flushGeneration() at the last block
    // The click is held back as much as the mixer holds the tracks back (plugin delay compensation), so it
    // stays together with them.
    float* clickScratch2{nullptr};   // the same size as clickScratch
    SampleDelayLine clickDelay;
    bool clickDelayHot{false};
    // Setting "Click: follows the sound": the click is delayed like the mix. Off: it plays at song time.
    std::atomic<bool> clickFollowsSound{true};

    // Input monitoring: one ring per audio take (the capture thread fills it while a take runs and its track has Monitor on).
    std::array<MonitorRing*, kMaxAudioTakes> monitors{};
    std::array<bool, kMaxAudioTakes> monitorPrimed{};   // audio thread: that ring holds enough that blocks can be filled evenly

    // Count-in before a take: the audio thread plays the clicks, then starts the transport itself, so the song
    // begins exactly where the last click ends. The UI sets the numbers, then countInActive (release); the audio
    // thread clears countInActive (release) when it has started the transport.
    std::atomic<bool> countInActive{false};
    std::size_t countInTotal{0};        // frames of the whole count-in
    std::size_t countInBeatFrames{0};
    int countInBeatsPerBar{4};
    std::size_t countInPos{0};          // audio thread: frames played so far
    // RecordSession::framesCounter() of each audio take being recorded (nullptr = none in that slot), written before
    // countInActive is set, and their values when the song started.
    std::array<const std::atomic<std::uint64_t>*, kMaxAudioTakes> captureFrames{};
    std::array<std::atomic<std::uint64_t>, kMaxAudioTakes> captureFramesAtPlay{};
};

static void renderSong(RtAudioContext* ctx, float* interleavedSamples, snd_pcm_uframes_t frames) noexcept;

// What is added on top of the song, whether it plays or not: the count-in clicks and the monitored input.
static void addInputsAndCountIn(RtAudioContext* ctx, float* out, snd_pcm_uframes_t frames) noexcept {
    const std::size_t n = std::min<std::size_t>(static_cast<std::size_t>(frames), ctx->scratchCap);
    if (n == 0 || ctx->channels == 0) return;

    if (ctx->countInActive.load(std::memory_order_acquire) && ctx->metronome != nullptr && ctx->clickScratch != nullptr) {
        ctx->metronome->renderCountIn(std::span<float>(ctx->clickScratch, n), ctx->countInPos, ctx->countInBeatFrames,
                                      ctx->countInBeatsPerBar, ctx->countInTotal);
        for (std::size_t i = 0; i < n; ++i) {
            for (unsigned int c = 0; c < ctx->channels; ++c) out[i * ctx->channels + c] += ctx->clickScratch[i];
        }
        ctx->countInPos += n;
        if (ctx->countInPos >= ctx->countInTotal) {   // the last click has been played: the song starts with the next block
            for (std::size_t i = 0; i < ctx->captureFrames.size(); ++i) {
                if (ctx->captureFrames[i] != nullptr) {
                    ctx->captureFramesAtPlay[i].store(ctx->captureFrames[i]->load(std::memory_order_acquire), std::memory_order_relaxed);
                }
            }
            ctx->transport->play();
            ctx->countInActive.store(false, std::memory_order_release);
        }
    }

    for (std::size_t k = 0; k < ctx->monitors.size(); ++k) {
        MonitorRing* const ring = ctx->monitors[k];
        if (ring == nullptr) continue;
        if (!ring->enabled()) {
            ring->trimTo(0);
            ctx->monitorPrimed[k] = false;
        } else if (ctx->scratchL != nullptr && ctx->scratchR != nullptr) {
            ring->trimTo(4096);   // never more than about 80 ms behind
            const std::size_t have = ring->available();
            // Start when a block plus a cushion is there, so uneven capture reads do not chop the sound.
            if (!ctx->monitorPrimed[k] && have >= n + 256) ctx->monitorPrimed[k] = true;
            if (ctx->monitorPrimed[k]) {
                if (have < n) {
                    ctx->monitorPrimed[k] = false;   // ran dry: wait for the cushion again
                } else {
                    ring->pop(ctx->scratchL, ctx->scratchR, n);
                    for (std::size_t i = 0; i < n; ++i) {
                        out[i * ctx->channels] += ctx->scratchL[i];
                        if (ctx->channels > 1) out[i * ctx->channels + 1] += ctx->scratchR[i];
                    }
                }
            }
        }
    }
}

static void rtAudioCallback(void* userData, float* interleavedSamples, snd_pcm_uframes_t frames) noexcept {
    auto* ctx = static_cast<RtAudioContext*>(userData);
    if (!ctx || !interleavedSamples || frames == 0) return;
    renderSong(ctx, interleavedSamples, frames);
    addInputsAndCountIn(ctx, interleavedSamples, frames);
}

static void renderSong(RtAudioContext* ctx, float* interleavedSamples, snd_pcm_uframes_t frames) noexcept {

    const std::size_t totalSamples = static_cast<std::size_t>(frames) * ctx->channels;
    std::fill_n(interleavedSamples, totalSamples, 0.0f);

    if (!ctx->transport || !ctx->mixer || !ctx->metronome) return;
    if (!ctx->transport->isPlaying()) {
        if (ctx->wasPlaying) {
            ctx->mixer->silenceMidiTracks();
            ctx->wasPlaying = false;
            ctx->tailLeft = ctx->mixer->hasEffects() ? ctx->tailFrames : 0;   // echoes and reverb ring out
        }
        ctx->clickDelay.forget(ctx->clickDelayHot);
        if (ctx->transport->state() == TransportState::Stopped) ctx->needClean = true;
        // A note played live (the computer keyboard) while nothing plays: the MIDI tracks render their live notes only.
        if (ctx->mixer->liveMidiBusy()) {
            const std::size_t n = std::min<std::size_t>(static_cast<std::size_t>(frames), ctx->scratchCap);
            ctx->mixer->renderMaster(0, n, std::span<float>(ctx->scratchL, n), std::span<float>(ctx->scratchR, n), true, true);
            for (std::size_t i = 0; i < n; ++i) {
                const std::size_t base = i * ctx->channels;
                interleavedSamples[base] = ctx->scratchL[i];
                if (ctx->channels > 1) interleavedSamples[base + 1] = ctx->scratchR[i];
            }
            ctx->tailLeft = ctx->mixer->hasEffects() ? ctx->tailFrames : 0;   // the effects ring out after the note
            return;
        }
        // A plugin changed a setting in its window (or asked for a flush) while nothing plays: its effects
        // run one block on silence, and the next one for what they hand back, so the change reaches the
        // sound and the saved settings. The output is thrown away.
        const std::uint32_t flushNow = ClapPluginInstance::flushGeneration();
        if (flushNow != ctx->flushSeen && ctx->tailLeft == 0 && ctx->mixer->hasEffects()) {
            ctx->flushSeen = flushNow;
            const std::size_t n = std::min(static_cast<std::size_t>(frames), ctx->scratchCap);
            ctx->mixer->renderMaster(0, n, std::span<float>(ctx->scratchL, n), std::span<float>(ctx->scratchR, n), true);
        }
        if (ctx->tailLeft > 0) {
            // Nothing plays, but the effects keep running on silence so their tails fade out.
            const std::size_t n = std::min({static_cast<std::size_t>(frames), ctx->scratchCap, ctx->tailLeft});
            ctx->mixer->renderMaster(0, n, std::span<float>(ctx->scratchL, n), std::span<float>(ctx->scratchR, n), true);
            for (std::size_t i = 0; i < n; ++i) {
                const std::size_t base = i * ctx->channels;
                interleavedSamples[base] = ctx->scratchL[i];
                if (ctx->channels > 1) interleavedSamples[base + 1] = ctx->scratchR[i];
            }
            ctx->tailLeft -= n;
        }
        return;
    }
    if (!ctx->wasPlaying) {   // play was just pressed
        ctx->mixer->restartAutomation();   // the lanes take their knobs back, also the ones moved by hand
        if (ctx->needClean) ctx->mixer->resetEffects();   // after a stop the song starts clean; after a pause it goes on
        ctx->needClean = false;
        ctx->tailLeft = 0;
    }
    ctx->wasPlaying = true;
    ctx->flushSeen = ClapPluginInstance::flushGeneration();   // (playing: every block is processed anyway)

    const std::size_t n = std::min<std::size_t>(static_cast<std::size_t>(frames), ctx->scratchCap);

    // The block may be cut at the loop end into several pieces; each is rendered at its own
    // timeline position into its own part of the scratch buffers.
    Transport::Segment segs[Transport::kMaxSegments];
    const std::size_t segCount = ctx->transport->advanceSegments(n, segs, Transport::kMaxSegments);
    std::size_t offset = 0;
    for (std::size_t s = 0; s < segCount; ++s) {
        const std::size_t len = segs[s].frames;
        ctx->mixer->renderMaster(
            segs[s].start,
            len,
            std::span<float>(ctx->scratchL + offset, len),
            std::span<float>(ctx->scratchR + offset, len)
        );
        ctx->metronome->renderBlock(std::span<float>(ctx->clickScratch + offset, len), *ctx->transport, segs[s].start, len);
        offset += len;
    }
    if (offset > 0 && ctx->clickScratch2 != nullptr) {
        std::copy_n(ctx->clickScratch, offset, ctx->clickScratch2);
        const std::size_t clickWant = ctx->clickFollowsSound.load(std::memory_order_relaxed)
                                          ? ctx->mixer->totalLatencySamples() : 0;   // 0: straight through
        ctx->clickDelay.processDelayed(clickWant, ctx->clickDelayHot,
                                       std::span<float>(ctx->clickScratch, offset), std::span<float>(ctx->clickScratch2, offset));
    }
    // Pieces that did not fit (stopped meanwhile, or too many) stay silent.
    for (std::size_t i = 0; i < offset; ++i) {
        const std::size_t base = i * ctx->channels;
        const float click = ctx->clickScratch[i];
        interleavedSamples[base] = ctx->scratchL[i] + click;
        if (ctx->channels > 1) {
            interleavedSamples[base + 1] = ctx->scratchR[i] + click;
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    ClapPluginInstance::setMainThread();   // plugin windows and timers belong to this thread
    std::uint32_t latencySeen = ClapPluginInstance::latencyGeneration();   // see the pumpAll call in the frame loop
    ClapPluginInstance::setEmbedFactory(&aura::ui::PluginWindow::make);   // a window for plugins that have none of their own
    Metronome metronome;
    metronome.setEnabled(false);

    constexpr snd_pcm_uframes_t kPeriodFrames = 512;
    static_assert(kPeriodFrames / Transport::kMinLoopFrames + 1 <= Transport::kMaxSegments,
                  "period too long for the loop segment limit");

    AudioConfig cfg{};
    AudioEngine engine(cfg, kPeriodFrames);

    Transport transport;
    transport.setBpm(120.0);
    transport.setTimeSignature(4, 4);

    // Every WAV loaded this session (clips point into it, so it must outlive the mixer's use).
    AudioPool audioPool;
    // Dropped WAV files are read on a worker thread; the clip is added when the file is ready.
    AudioLoader audioLoader;
    struct PendingDrop {
        std::uint64_t id{0};
        std::uint64_t generation{0};        // projectGeneration when the file was dropped
        std::size_t track{0};
        const AudioTrack* trackPtr{nullptr};   // the track as it was (compared, never used)
        double beat{0.0};
        std::string name;
        // A take just recorded (not a dropped file): where it starts on the timeline, how much of the file's
        // start to leave out, and how many frames the input lost.
        bool recorded{false};
        std::size_t startFrame{0};
        std::size_t skipFrames{0};
        std::uint64_t lostFrames{0};
        std::uint64_t group{0};             // the takes of one Record press share a group: they land as one undo step
    };
    std::vector<PendingDrop> pendingDrops;
    struct RecordedTake {
        PendingDrop drop;
        const AudioClipData* data{nullptr};
    };
    struct RecordGroup {
        std::size_t waiting{0};               // takes still loading
        std::vector<RecordedTake> ready;      // takes loaded and worth a clip
    };
    std::map<std::uint64_t, RecordGroup> recordGroups;
    std::uint64_t recordGroupCounter = 0;
    // Bumped when tracks may have moved or gone (remove, open): a file that finishes loading after
    // that is not put on "track N" any more, which could be another track by now.
    std::uint64_t projectGeneration = 0;

    Mixer mixer;
    mixer.prepare(kPeriodFrames, static_cast<double>(engine.sampleRate()));
    MixerTrack& track1 = mixer.addTrack("Here lies the name");
    MixerTrack& track2 = mixer.addTrack("Another track");

    engine.setTransport(&transport);
    engine.setMixer(&mixer);

    const unsigned int channels = std::max(1u, engine.channels());
    std::vector<float> scratchL(kPeriodFrames, 0.0f);
    std::vector<float> scratchR(kPeriodFrames, 0.0f);

    // The demo clips (kept in the pool so Save can write their path).
    const auto addDemoClip = [&audioPool](MixerTrack& track, const char* file) {
        AudioClipData data = loadClipOrEmpty(file);
        if (data.empty()) {
            std::cerr << "Failed to load " << file << " or file is empty\n";
            return;
        }
        const auto shared = std::make_shared<const AudioClipData>(std::move(data));
        audioPool.adopt(file, shared);
        track.track->addClip(AudioClip{
            .data = shared.get(),
            .timelineStartFrame = 0,
            .sourceOffsetFrame = 0,
            .lengthFrames = shared->frameCount()
        });
    };
    addDemoClip(track1, "test_a.wav");
    addDemoClip(track2, "test_b.wav");

    metronome.prepare(static_cast<double>(engine.sampleRate()));
    std::vector<float> clickScratch(kPeriodFrames, 0.0f);
    std::vector<float> clickScratch2(kPeriodFrames, 0.0f);

    engine.setMasterGain(1.25f);
    mixer.attachMasterGain(engine.masterGainAtomic());   // (the master lane moves this fader)

    MidiPatternStore patternStore;
    const std::uint32_t demoPatternId = patternStore.add("Pattern 1");
    MidiPattern& demoPattern = patternStore.pattern(demoPatternId);
    {
        const std::uint8_t arp[4] = {60, 64, 67, 72};
        for (int i = 0; i < 16; ++i) {
            MidiNote n{};
            n.pitch = arp[i % 4];
            n.velocity = static_cast<std::uint8_t>(70 + (i % 4) * 15);
            n.startBeat = i * 1.0;
            n.durationBeats = 0.5;
            demoPattern.addNote(n);
        }
    }

    patternStore.publish(demoPatternId);

    // One clip placed at the start of the song, on its own MIDI track: the 16 beats of the demo
    // arpeggio. Notes drawn in the piano roll past the end of the clip are not played.
    const MidiClipInstance demoInstance{
        .patternId = demoPatternId,
        .startBeat = 0.0,
        .lengthBeats = 16.0,
        .offsetBeats = 0.0,
    };
    MixerTrack& midiTrack = mixer.addMidiTrack("MIDI");
    midiTrack.midi->addInstance(demoInstance);

    // The MIDI tracks play their own synths inside the mixer.
    mixer.setMidiSource(&patternStore, &transport);

    // The inputs, for the audio callback to add to the output (see RtAudioContext::monitors): one ring per audio take slot,
    // on the heap (each is 128 KB).
    const auto monitorRings = std::make_unique<std::array<MonitorRing, kMaxAudioTakes>>();
    RtAudioContext rtAudioCtx{
        .transport = &transport,
        .mixer = &mixer,
        .metronome = &metronome,
        .scratchL = scratchL.data(),
        .scratchR = scratchR.data(),
        .clickScratch = clickScratch.data(),
        .scratchCap = std::min({scratchL.size(), scratchR.size(), clickScratch.size()}),
        .channels = channels,
        .wasPlaying = false,
        .tailFrames = static_cast<std::size_t>(engine.sampleRate()) * 5,   // 5 seconds
        .clickScratch2 = clickScratch2.data(),
        .clickDelay = {},
        .clickDelayHot = false,
        .clickFollowsSound = true,   // set from the settings each frame
    };
    rtAudioCtx.clickDelay.prepare(static_cast<std::size_t>(engine.sampleRate() * 0.75));   // = the mixer's most
    engine.setCallback(&rtAudioCallback, &rtAudioCtx);

    std::cout << "AURA (UI) v" << aura::versionString() << '\n';

    engine.start();

    const auto settingsPath = aura::ui::AppSettings::defaultPath();
    aura::ui::AppSettings settings = aura::ui::AppSettings::load(settingsPath);
    aura::ui::theme::setTheme(static_cast<aura::ui::theme::ThemeId>(settings.theme));
    aura::ui::SettingsDropdownState settingsState;
    bool settingsHoldsMouse = false;   // the click that closed the dropdown is still held down
    aura::ui::PopupMenuState trackMenuState;
    trackMenuState.below = true;       // the button is at the top: the menu hangs below it
    bool trackMenuHoldsMouse = false;  // same, for the "+ Track" menu
    // The menu has two lists: the main one, and the question before removing a track that has
    // clips on it (it replaces the main list in the same place).
    bool trackMenuConfirm = false;
    // Item ids of the track menu. "Colour" opens a submenu; what it returns is below.
    enum TrackMenuItemId : int { kAddAudio = 0, kAddMidi, kDuplicate, kRename, kColour, kRemove, kCollapseAll, kExpandAll };
    constexpr int kColourBase = 100;     // the colour submenu returns kColourBase + the colour number
    constexpr int kRemoveConfirm = 200;  // "Remove track" in the question
    constexpr int kRemoveCancel = 201;
    // The region menu (right-click on the ruler or empty lane space) replaces the main list too.
    bool trackMenuRegion = false;
    // The piano roll menu (right-click on empty grid): Paste, Select all, Deselect, Copy, Cut, Delete.
    // The chosen one is carried out by the roll's own widget next frame, as if its key was pressed.
    bool trackMenuRoll = false;
    constexpr int kRollPaste = 400, kRollSelectAll = 401, kRollDeselect = 402,
                  kRollCopy = 403, kRollCut = 404, kRollDelete = 405;
    // The input device list of an audio track (the inspector's device button): the same menu, with its own items.
    // Choosing one is one undo step. The labels live here because the menu items only point at them.
    bool trackMenuDevice = false;
    constexpr int kDeviceBase = 1000;    // the list returns kDeviceBase + the entry's number
    bool deviceMenuRequest = false;      // the device button was clicked: open the list next frame, at the mouse
    float deviceMenuX = 0.0f, deviceMenuY = 0.0f;
    std::size_t deviceMenuTrack = 0;
    std::vector<std::string> deviceMenuNames;    // what is saved in TrackInput::audioDevice
    std::vector<std::string> deviceMenuLabels;   // what the list shows
    std::vector<aura::ui::PopupMenuItem> deviceMenuItems;
    int rollAction = 0;                  // one of the above, 0 = none
    float rollMenuAtX = 0.0f, rollMenuAtY = 0.0f;   // where the menu was opened, in the roll's own pixels
    bool rollMenuOsReq = false;          // the roll window asked for a menu ...
    int rollMenuSX = 0, rollMenuSY = 0;  // ... at this screen position
    bool trackMenuFromMixer = false;   // the menu was opened on a mixer strip: Rename edits the name there
    bool trackMenuInOs = false;        // trackMenuState is shown by osPopup, not drawn in the main window
    bool rollWindowPressed = false;    // a mouse button went down in the roll window last frame
    constexpr int kAddLoop = 300, kLoopToggle = 301, kRemoveLoop = 302, kClearSel = 303,
                  kRegionCollapseAll = 304, kRegionExpandAll = 305;


    aura::ui::SnapshotBridge bridge;
    aura::ui::UiWindow window(aura::ui::UiConfig{
        .title = "Audio Utility for Realtime Arrangement - v" AURA_VERSION_STR,
        .width = 800,
        .height = 600,
        .targetFps = static_cast<std::uint32_t>(settings.maxFps),
        .vsync = true,
    });
    aura::ui::UiRenderer renderer;

    if (!window.isValid()) {
        std::cerr << "Failed to initialize UI window\n";
        engine.stop();
        engine.setMixer(nullptr);
        engine.setTransport(nullptr);
        return 1;
    }

    SDL_Cursor* const defaultCursor = SDL_GetCursor();
    SDL_Cursor* const resizeCursor = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_SIZENS);
    SDL_Cursor* const resizeHorizCursor = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_SIZEWE);
    SDL_Cursor* const resizeDiagCursor = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_SIZENWSE);
    SDL_Cursor* const resizeDiag2Cursor = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_SIZENESW);
    int activeCursorMode = 0; // 0 = default, 1 = vertical (SIZENS), 2 = horizontal (SIZEWE), 3 = diagonal (SIZENWSE), 4 = diagonal (SIZENESW)

    constexpr std::uint64_t kInputHoldMs = 350u;

    aura::ui::MixerState mixerState;

    // The mixer in its own OS window (F4); see the F4 handling below. (Declared after `window`: it
    // must be destroyed first.)
    aura::ui::DetachedMixer detachedMixer;
    aura::ui::AppSettings::FloatPlace mixerWinPlace{};   // the mixer window's last rect (kept after it closes)
    aura::ui::AppSettings::FloatPlace mixerWinSeen{};    // the rect seen last frame
    std::uint64_t mixerWinMovedMs = 0;                   // when it last changed: saved once it has been still a moment
    // The piano roll in its own OS window (Shift+F2 / the strip button): the same PianoRollWidget
    // and PianoRollState as the docked tab, so the edit and undo code below serves both.
    aura::ui::OsWindow rollWindow;
    aura::ui::AppSettings::FloatPlace rollWinPlace{};
    aura::ui::AppSettings::FloatPlace rollWinSeen{};
    std::uint64_t rollWinMovedMs = 0;
    // The track menu as its own OS window, when it was opened from the mixer window (see trackMenuInOs).
    aura::ui::OsPopupMenu osPopup;
    struct ExtraWindows {
        aura::ui::DetachedMixer* mixer;
        aura::ui::OsWindow* roll;
        aura::ui::OsPopupMenu* popup;
    } extraWindows{&detachedMixer, &rollWindow, &osPopup};
    window.setExtraEventHandler(
        [](const SDL_Event& ev, void* user) {
            auto* w = static_cast<ExtraWindows*>(user);
            if (aura::ui::PluginWindow::handleEvent(ev)) return;   // a plugin's window
            if (!w->popup->handleEvent(ev) && !w->mixer->handleEvent(ev)) w->roll->handleEvent(ev);
        },
        &extraWindows);
    aura::ui::TimelineState timelineState;
    UndoStack undoStack;
    AutomationRecorder autoRecorder;   // knob moves recorded into armed automation lanes while playing
    bool recWasPlaying = false;
    timelineState.recorder = &autoRecorder;

    // Piano roll undo: the notes as of the last finished edit (selection flags stripped).
    const auto notesWithoutSelection = [](const std::vector<MidiNote>& src) {
        std::vector<MidiNote> out = src;
        for (MidiNote& n : out) n.selected = false;
        return out;
    };
    const auto sameNotes = [](const std::vector<MidiNote>& a, const std::vector<MidiNote>& b) {
        if (a.size() != b.size()) return false;
        for (std::size_t i = 0; i < a.size(); ++i) {
            if (a[i].pitch != b[i].pitch || a[i].velocity != b[i].velocity ||
                a[i].channel != b[i].channel || a[i].startBeat != b[i].startBeat ||
                a[i].durationBeats != b[i].durationBeats) return false;
        }
        return true;
    };
    std::vector<MidiNote> committedNotes;
    std::uint32_t committedPatternId = kNoPattern;   // which pattern committedNotes belongs to

    // The clip the piano roll is editing (set by double-clicking a MIDI clip on the timeline).
    // None until then. The clip is looked up again every frame, so moving or trimming it is fine.
    struct RollTarget {
        bool open{false};
        int track{-1};
        int clip{-1};
        std::uint32_t patternId{kNoPattern};
    } rollTarget;

    bool rollFocusPending = false;   // scroll the roll to the clip's notes once it is on screen

    aura::ui::BottomPanelState panelState;
    aura::ui::SidePanelState leftPanelState;

    // The browser (left panel): lists the folder the app was started in. Files dropped on a lane are
    // loaded once and kept for the whole session (the audio thread points at them), so they are
    // never freed while the clips may still play.
    aura::ui::BrowserState browserState;

    // CLAP effects installed on this computer. A worker thread looks for them; the lists are copied
    // here whenever the scan has found something new.
    ClapScanner clapScanner;
    std::vector<ClapPluginEntry> clapPlugins;
    std::vector<std::string> clapLabels;   // "Name  (vendor)", the inspector's plugin list
    unsigned clapSeenGeneration = ~0u;
    clapScanner.start(settings.clapFolders);
    bool browserTyping = false;   // the pattern-name box has the keyboard (text input is on)

    // The computer keyboard as a MIDI keyboard (the piano button in the transport bar): it plays the armed MIDI tracks
    // (else the selected one) live, also while nothing plays. Not saved with the project.
    bool pianoKeysOn = false;
    int pianoBase = 48;                 // MIDI note of the lowest key (Z): C3 here, C4 = 60 = middle C
    std::vector<int> pianoTargets;      // the tracks the keys and controllers play now (armed MIDI tracks, else the selected one)
    std::array<int, aura::ui::kPianoKeyCount> pianoPressed{};   // key index -> the note it started, -1 = up
    pianoPressed.fill(-1);

    // MIDI controllers: one ALSA input port ("AURA: MIDI In"); the controllers chosen in the settings box are connected
    // to it, any number at once. Their notes play the same track as the computer keyboard (armed MIDI track, else the
    // selected one). A thread reads the port; it wakes the UI (an SDL event) so a note is not left waiting for the
    // idle timeout.
    MidiInput midiIn;
    MidiPorts midiPorts;
    HeldNotes held;   // which track holds which note, and who holds it (a controller: client << 8 | port, see midiIdOf)
    std::vector<MidiSource> midiSources;         // what was found at the last scan
    std::vector<std::string> midiPrevChosen = settings.midiControllers;
    std::uint64_t midiScanMs = 0;
    {
        const std::uint32_t wakeType = SDL_RegisterEvents(1);
        if (wakeType != static_cast<std::uint32_t>(-1)) {
            midiIn.setWakeCallback([wakeType]() {
                SDL_Event e{};
                e.type = wakeType;
                SDL_PushEvent(&e);
            });
        }
        if (midiIn.open("AURA", "MIDI In") && midiPorts.open(midiIn.clientId(), midiIn.portId())) {
            settings.midiAvailable = true;
        } else {
            settings.midiAvailable = false;
            std::cerr << "No MIDI sequencer: controllers cannot be used.\n";
        }
    }
    // Ends the notes a vanished controller still holds (defined below, once the piano helpers exist).
    std::function<void(int)> releaseMidiHeldBy;
    // One input of a controller (a keyboard can have several: its own, "master", "mackie control"...): ALSA client and port.
    const auto midiIdOf = [](const MidiSource& s) { return static_cast<std::uint16_t>((s.client << 8) | s.port); };
    // Looks for controllers (fills the settings box's list) and connects the chosen ones that are not connected yet.
    const auto scanMidi = [&]() {
        if (!midiPorts.isOpen()) return;
        midiSources = midiPorts.list();
        if (releaseMidiHeldBy) releaseMidiHeldBy(0);   // one that was unplugged since the last scan (not set yet at the first scan)
        std::vector<std::string> names;
        for (const MidiSource& s : midiSources) {
            names.push_back(s.name);
            const bool chosen = std::find(settings.midiControllers.begin(), settings.midiControllers.end(), s.name) !=
                                settings.midiControllers.end();
            if (chosen && !midiPorts.isConnected(s)) (void)midiPorts.connect(s);
        }
        if (names != settings.midiFound.names) settings.midiFound.names = std::move(names);
    };
    scanMidi();


    // The inspector (right panel): the selected track and clip.
    aura::ui::InspectorState inspectorState;
    static_assert(aura::ui::InspectorWidget::kSends == kMaxSendsPerTrack && aura::ui::InspectorWidget::kBuses == static_cast<int>(kMaxReturnBuses));
    bool pickTyping = false;      // the "+ lane" list's search row has the keyboard (text input is on)
    bool inspectorTyping = false;   // one of its boxes has the keyboard (text input is on)
    // A mixer strip name being edited: strip numbers past the last track are return buses. The number of
    // tracks when the edit started: a track added or removed meanwhile would shift the strips, so it ends the edit.
    std::size_t renameStartTracks = 0;
    aura::ui::ToastState toastState;   // app-wide messages (bottom right)
    {
        std::error_code ec;
        browserState.root = std::filesystem::current_path(ec).string();
        if (ec) browserState.root.clear();
    }

    // The project file: where Ctrl+S writes (empty = not saved yet), its name, and what the project
    // looked like at the last save / open (to tell whether opening another one would lose work).
    std::string projectPath;
    std::string projectName = "Untitled";
    std::string savedJson;
    std::string pendingOpen;     // a project the user asked to open while there were unsaved changes
    float pendingOpenSec = 0.0f;
    bool projectDirty = false;   // changed since the last save / open (checked every second or so: title "*")
    float dirtyCheckSec = 0.0f;
    float quitConfirmSec = 0.0f; // the window was closed with unsaved changes: closing again within this time quits
    aura::ui::ProjectDialogState projectDialog;   // the Save As / Open box
    bool projectDialogTyping = false;
    const auto projectDir = [&]() -> std::string {
        return projectPath.empty() ? browserState.root : std::filesystem::path(projectPath).parent_path().string();
    };
    const auto captureNow = [&](std::size_t* skipped = nullptr) {
        const ProjectLoopData loop{timelineState.hasLoop, timelineState.loopOn,
                                   timelineState.loopStartBeat, timelineState.loopEndBeat};
        ProjectSession session = captureProject(mixer, patternStore, transport, audioPool, engine.sampleRate(), loop,
                                                projectName, projectDir(), skipped);
        session.autoRecord = timelineState.autoRecord;
        return session;
    };
    // ---- Render... (bounce the project to a WAV file) ----
    // The audio engine is stopped while it runs: the job drives the live mixer a slice per frame on
    // this thread, so nothing else touches the mixer meanwhile (input is blocked, see blockInput).
    std::unique_ptr<OfflineRenderJob> renderJob;
    Transport renderTransport;   // the clock the MIDI tracks read during a render
    std::atomic<float> renderMasterGain{1.0f};   // the master fader during a render (see toggleRender)
    std::string renderFile;      // the file name shown in the messages
    const auto restoreLiveAudio = [&]() {
        mixer.setMidiSource(&patternStore, &transport);
        mixer.silenceMidiTracks();   // engine is stopped: safe
        mixer.prepare(kPeriodFrames, static_cast<double>(engine.sampleRate()));
        mixer.attachMasterGain(engine.masterGainAtomic());   // (the master lane may move the fader again)
        engine.start();
    };
    const auto toggleRender = [&]() {
        namespace fs = std::filesystem;
        if (renderJob) {   // the button is "cancel" while it runs
            renderJob->cancel();
            renderJob.reset();
            restoreLiveAudio();
            toastState.push("Render cancelled.");
            return;
        }
        std::size_t skipped = 0;
        const ProjectSession session = captureNow(&skipped);
        projectDirty = projectToJson(session) != savedJson;   // for a close during the render
        // Next to the project file (or in the browser's folder), never over an existing file.
        const fs::path base = !projectPath.empty() ? fs::path(projectPath).parent_path()
                            : (browserState.root.empty() ? fs::path(".") : fs::path(browserState.root));
        fs::path target = fs::absolute(base / (projectName + " render.wav"));
        std::error_code ec;
        for (int n = 2; fs::exists(target, ec) && n < 1000; ++n) {
            target = fs::absolute(base / (projectName + " render " + std::to_string(n) + ".wav"));
        }
        OfflineRenderConfig cfg;
        cfg.outputWavPath = target.string();
        cfg.sampleRate = engine.sampleRate();
        cfg.periodFrames = kPeriodFrames;       // the engine's period: the mixer's buffers stay as they are
        cfg.tailFrames = engine.sampleRate();   // one second for the release of the last notes
        cfg.renderSynth = false;                // the old single-synth path; MIDI tracks render in the mixer
        cfg.renderMetronome = false;

        transport.stop();
        engine.stop();
        mixer.silenceMidiTracks();
        // The render uses the master fader too: a copy of its level that the master lane drives (the live fader stays as it is).
        renderMasterGain.store(engine.masterGain(), std::memory_order_release);
        mixer.attachMasterGain(&renderMasterGain);
        cfg.masterGain = &renderMasterGain;
        mixer.setMidiSource(&patternStore, &renderTransport);
        auto job = std::make_unique<OfflineRenderJob>();
        if (!job->start(session, mixer, cfg, &renderTransport)) {
            restoreLiveAudio();
            toastState.push("Could not render: " + job->error(), aura::ui::ToastLevel::Error);
            return;
        }
        renderJob = std::move(job);
        renderFile = target.filename().string();
        toastState.push("Rendering " + renderFile + "... click Render again to cancel.", aura::ui::ToastLevel::Info, 5.0f);
        if (skipped > 0) {
            toastState.push(std::to_string(skipped) + " clip(s) could not be included.", aura::ui::ToastLevel::Warning);
        }
    };
    const auto showProjectTitle = [&]() {
        const std::string label = projectPath.empty() ? "untitled" : std::filesystem::path(projectPath).filename().string();
        window.setTitle(label + (projectDirty ? "*" : "") + " - AURA v" + std::string(aura::versionString()));
    };
    savedJson = projectToJson(captureNow());
    projectDirty = false;
    showProjectTitle();
    // `aura some.aura` (what a double-click in the file manager runs): open it on the first frame.
    if (argc > 1 && argv[1] != nullptr && argv[1][0] != '\0') {
        std::string arg = argv[1];
        if (arg.rfind("file://", 0) == 0) {   // some file managers pass a URL: file:///home/me/my%20song.aura
            std::string plain;
            for (std::size_t i = 7; i < arg.size(); ++i) {
                const auto hex = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
                if (arg[i] == '%' && i + 2 < arg.size() && hex(arg[i + 1]) >= 0 && hex(arg[i + 2]) >= 0) {
                    plain += static_cast<char>(hex(arg[i + 1]) * 16 + hex(arg[i + 2]));
                    i += 2;
                } else {
                    plain += arg[i];
                }
            }
            arg = plain;
        }
        browserState.openPath = std::filesystem::absolute(arg).string();
        browserState.openReady = true;
        std::cerr << "AURA: asked to open " << browserState.openPath << "\n";
    }
    aura::ui::SidePanelState rightPanelState;
    aura::ui::PianoRollState rollState;

    // Panel layout from the last run.
    leftPanelState.customWidthPx = static_cast<float>(settings.leftWidth);
    rightPanelState.customWidthPx = static_cast<float>(settings.rightWidth);
    panelState.customHeightPx = static_cast<float>(settings.bottomHeight);
    leftPanelState.collapsed = settings.leftCollapsed;
    rightPanelState.collapsed = settings.rightCollapsed;
    panelState.collapsed = settings.bottomCollapsed;
    panelState.tab = settings.bottomTab == 2 ? aura::ui::BottomPanelState::Tab::Fx
                   : settings.bottomTab == 1 ? aura::ui::BottomPanelState::Tab::PianoRoll
                                             : aura::ui::BottomPanelState::Tab::Mixer;
    // Floating panels from the last run (their rect is clamped into the window when drawn).
    {
        using AS = aura::ui::AppSettings;
        const auto toRect = [](const AS::FloatPlace& f) {
            return aura::ui::RectPx{static_cast<float>(f.x), static_cast<float>(f.y),
                                    static_cast<float>(f.w), static_cast<float>(f.h)};
        };
        for (int i = 0; i < aura::ui::BottomPanelState::kTabCount; ++i) {
            const AS::FloatPlace& f = settings.floats[AS::kFloatMixer + i];
            auto& fl = panelState.floater(aura::ui::BottomPanelState::tabAt(i));
            fl.rect = toRect(f);
            fl.floating = f.floating;
        }
        panelState.keepDockedTabValid();
        leftPanelState.floatRect = toRect(settings.floats[AS::kFloatLeft]);
        leftPanelState.floating = settings.floats[AS::kFloatLeft].floating;
        rightPanelState.floatRect = toRect(settings.floats[AS::kFloatRight]);
        rightPanelState.floating = settings.floats[AS::kFloatRight].floating;

        // The mixer's OS window: where it was last, and whether it was open (reopened below).
        mixerWinPlace = settings.floats[AS::kOsMixer];
        rollWinPlace = settings.floats[AS::kOsRoll];
    }

    // Opens an OS window where it was last (or, if that place is no longer on a display, at a default
    // place) and takes its tab out of the bottom panel. `open` is the window's own open().
    const auto openTabWindow = [&](const char* label, aura::ui::AppSettings::FloatPlace& place,
                                   aura::ui::AppSettings::FloatPlace& seen, std::uint64_t& movedMs,
                                   aura::ui::BottomPanelState::Tab tab, int defaultW, int defaultH, auto&& open) -> bool {
        int x = place.x, y = place.y, w = place.w, h = place.h;
        // A saved 0, 0 is "unknown" (native Wayland cannot report positions): the size is still used.
        const bool knowsPosition = aura::ui::OsWindow::positionIsReliable() && !(x == 0 && y == 0);
        bool placed = false;
        if (w > 0 && h > 0) {
            if (knowsPosition) {
                placed = aura::ui::OsWindow::restoreRect(x, y, w, h);
            } else {
                aura::ui::OsWindow::defaultPlacement(SDL_GL_GetCurrentWindow(), x, y, w, h);
                placed = true;
            }
        }
        if (!placed) {
            w = defaultW;
            h = defaultH;
            aura::ui::OsWindow::defaultPlacement(SDL_GL_GetCurrentWindow(), x, y, w, h);
        }
        std::cerr << label << " window: " << (placed ? "restored" : "default") << " " << w << "x" << h << " at " << x << ',' << y
                  << " (video driver " << (SDL_GetCurrentVideoDriver() != nullptr ? SDL_GetCurrentVideoDriver() : "?") << ")\n";
        if (!open(x, y, w, h)) return false;
        // The new window's rect only counts once it has stayed the same for a moment. Without this a
        // quick close and reopen compared the first frame's values (before the window manager has
        // placed and sized it) with the old window's timer and saved them at once.
        seen = aura::ui::AppSettings::FloatPlace{};
        movedMs = SDL_GetTicks64();
        panelState.popOut(tab);
        panelState.floater(tab).osWindow = true;
        return true;
    };
    const auto openMixerWindow = [&]() -> bool {
        return openTabWindow("Mixer", mixerWinPlace, mixerWinSeen, mixerWinMovedMs, aura::ui::BottomPanelState::Tab::Mixer, 900, 322,
                             [&](int x, int y, int w, int h) {
                                 const bool ok = detachedMixer.open(x, y, w, h);
                                 if (ok) detachedMixer.setAlwaysOnTop(mixerWinPlace.pinned);   // as it was last time
                                 return ok;
                             });
    };
    const auto openRollWindow = [&]() -> bool {
        return openTabWindow("Piano roll", rollWinPlace, rollWinSeen, rollWinMovedMs, aura::ui::BottomPanelState::Tab::PianoRoll, 900, 400,
                             [&](int x, int y, int w, int h) {
                                 const bool ok = rollWindow.open("AURA - Piano Roll", x, y, w, h);
                                 if (ok) rollWindow.setAlwaysOnTop(rollWinPlace.pinned);
                                 return ok;
                             });
    };
    if (settings.floats[aura::ui::AppSettings::kOsMixer].floating && !openMixerWindow()) {
        std::cerr << "Could not reopen the mixer window\n";
    }
    if (settings.floats[aura::ui::AppSettings::kOsRoll].floating && !openRollWindow()) {
        std::cerr << "Could not reopen the piano roll window\n";
    }
    rollState.snapIndex = static_cast<std::uint8_t>(settings.snapIndex);
    timelineState.pxPerBeat = static_cast<float>(settings.timelineZoom);
    timelineState.snapIndex = settings.timelineSnap;
    timelineState.follow = settings.timelineFollow;

    std::uint64_t prevFrameMs = SDL_GetTicks64();
    std::uint64_t activeHoldUntilMs = prevFrameMs + kInputHoldMs;
    int pollTimeoutMs = 0;

    aura::ui::MouseInputState initialMouse = window.mouseState();
    float prevMouseX = initialMouse.x;
    float prevMouseY = initialMouse.y;

    // Audio health, checked about once a second: xruns and slow callbacks are printed when they happen
    // (AURA_AUDIO_STATS=1 prints every second), and an audio thread that stopped on an error is
    // reported and started again.
    const bool audioStatsAlways = std::getenv("AURA_AUDIO_STATS") != nullptr;
    std::uint64_t audioCheckMs = 0;
    std::uint64_t seenXruns = 0;
    int reportedAudioError = 0;

    // ---- Audio recording: the armed tracks' red dots and the Record button; one take per armed audio track ----
    // recSessions[i] records takes[i]. Made when first needed and kept (a session holds a 2 MB ring, and the audio thread
    // keeps a pointer to its frame counter).
    std::array<std::unique_ptr<RecordSession>, kMaxAudioTakes> recSessions;
    const auto sessionAt = [&](std::size_t k) -> RecordSession& {
        if (!recSessions[k]) recSessions[k] = std::make_unique<RecordSession>();
        return *recSessions[k];
    };
    for (std::size_t k = 0; k < kMaxAudioTakes; ++k) rtAudioCtx.monitors[k] = &(*monitorRings)[k];
    struct ActiveTake {
        bool active{false};
        bool primary{false};              // opened the device; the takes on the same device follow this one
        std::string path;
        std::size_t track{0};
        const AudioTrack* trackPtr{nullptr};
        std::uint64_t generation{0};
        std::size_t startFrame{0};        // the timeline frame where the take began
        std::size_t skipFrames{0};        // frames of the file left out at its start (before Play, and the round trip)
        std::size_t lastPos{0};           // the playhead last frame: a jump back (loop, seek) ends the take
        bool waitingPlay{false};          // a count-in is playing: the song (and skipFrames) is not known yet
        std::size_t roundTrip{0};
        bool monitor{false};              // this track's input is played through the speakers while the take runs
        float meterL{0.0f};               // the input level (shown in the track's header meter)
        float meterR{0.0f};
    };
    std::array<ActiveTake, kMaxAudioTakes> takes;
    const auto anyAudioTake = [&]() {
        return std::any_of(takes.begin(), takes.end(), [](const ActiveTake& t) { return t.active; });
    };
    const auto armedTracks = [&](bool midi) {
        std::vector<int> list;
        for (std::size_t i = 0; i < mixer.trackCount(); ++i) {
            const MixerTrack& t = mixer.trackAt(i);
            if (t.recArm && !t.isRemoved() && t.isMidi() == midi) list.push_back(static_cast<int>(i));
        }
        return list;
    };
    // ---- MIDI recording: notes played on the armed MIDI tracks (computer keyboard, controllers) while Record runs ----
    struct MidiTake {
        MidiTake() { open.fill(-1); }
        std::size_t track{0};
        std::uint64_t generation{0};
        double startBeat{0.0};          // timeline beat where the take began = where its clip starts
        std::size_t startFrame{0};
        std::size_t lastPos{0};
        std::vector<MidiNote> notes;    // start beats relative to the clip start
        std::array<int, 128> open{};    // pitch -> index in `notes` of the note still held, -1 = none
        std::array<bool, 128> pedalHeld{};   // the key is up and only the pedal holds the note
    };
    std::vector<MidiTake> mtakes;       // one per armed MIDI track, while recording
    const auto mtakeFor = [&](std::size_t track) -> MidiTake* {
        for (MidiTake& m : mtakes) if (m.track == track) return &m;
        return nullptr;
    };
    // Where the playhead is, in beats, for a note the player hears now: the song is heard about one output buffer
    // late, so the player is that much behind the playhead.
    const auto midiTakeBeatNow = [&]() {
        const double sr = static_cast<double>(engine.sampleRate());
        const std::size_t pos = transport.positionFrames();
        const std::size_t lat = static_cast<std::size_t>(engine.bufferFrames());
        return transport.framesToBeats(pos > lat ? pos - lat : 0, sr);
    };
    const auto midiTakeNoteOff = [&](std::size_t track, int pitch) {
        MidiTake* m = mtakeFor(track);
        if (m == nullptr || pitch < 0 || pitch > 127) return;
        int& slot = m->open[static_cast<std::size_t>(pitch)];
        if (slot < 0) return;
        MidiNote& n = m->notes[static_cast<std::size_t>(slot)];
        n.durationBeats = std::max(0.03125, std::max(0.0, midiTakeBeatNow() - m->startBeat) - n.startBeat);
        slot = -1;
    };
    // The sustain pedal and the wheels of each MIDI track, as the hand last set them (to put them back, see pianoReleaseAll).
    struct LiveCtl {
        bool sustain{false};
        int bend{8192};
        int mod{0};
    };
    std::array<LiveCtl, kMaxTracks> liveCtl{};
    // A key comes up: the note ends now, or (pedal down) when the pedal comes up.
    const auto midiTakeRelease = [&](std::size_t track, int pitch) {
        MidiTake* m = mtakeFor(track);
        if (m == nullptr || track >= kMaxTracks || pitch < 0 || pitch > 127) return;
        if (liveCtl[track].sustain) { if (m->open[static_cast<std::size_t>(pitch)] >= 0) m->pedalHeld[static_cast<std::size_t>(pitch)] = true; }
        else midiTakeNoteOff(track, pitch);
    };
    const auto midiTakeNoteOn = [&](std::size_t track, int pitch, int velocity) {
        MidiTake* m = mtakeFor(track);
        if (m == nullptr || pitch < 0 || pitch > 127) return;
        if (m->pedalHeld[static_cast<std::size_t>(pitch)]) {   // struck again under the pedal: the old note ends, a new one starts
            m->pedalHeld[static_cast<std::size_t>(pitch)] = false;
            midiTakeNoteOff(track, pitch);
        }
        if (m->open[static_cast<std::size_t>(pitch)] >= 0) return;
        MidiNote n;
        n.pitch = static_cast<std::uint8_t>(pitch);
        n.velocity = static_cast<std::uint8_t>(std::clamp(velocity, 1, 127));
        n.startBeat = std::max(0.0, midiTakeBeatNow() - m->startBeat);
        n.durationBeats = -1.0;   // still held
        m->open[static_cast<std::size_t>(pitch)] = static_cast<int>(m->notes.size());
        m->notes.push_back(n);
    };
    const auto midiTakeCloseAll = [&]() {
        for (MidiTake& m : mtakes) {
            for (int p = 0; p < 128; ++p) midiTakeNoteOff(m.track, p);
            m.pedalHeld.fill(false);
        }
    };
    const auto pianoMidiTrack = [&](int index) -> MixerTrack* {
        if (index < 0 || static_cast<std::size_t>(index) >= mixer.trackCount()) return nullptr;
        MixerTrack& t = mixer.trackAt(static_cast<std::size_t>(index));
        return (!t.isRemoved() && t.isMidi()) ? &t : nullptr;
    };
    // The pedal of one track, from a controller or the computer keyboard: its synth, and its recorded notes. While it is
    // down, a key that comes up does not end its recorded note (the note lasts until the pedal comes up, as it sounds).
    const auto applyPedal = [&](std::size_t track, bool down) {
        if (track >= kMaxTracks || down == liveCtl[track].sustain) return;
        liveCtl[track].sustain = down;
        if (MixerTrack* t = pianoMidiTrack(static_cast<int>(track))) t->midi->liveSustain(down);
        if (!down) {   // pedal up: the notes it held end now
            if (MidiTake* m = mtakeFor(track)) {
                for (int p = 0; p < 128; ++p) {
                    if (m->pedalHeld[static_cast<std::size_t>(p)]) midiTakeNoteOff(track, p);
                }
                m->pedalHeld.fill(false);
            }
        }
    };
    // Every held piano key lets go (other tracks, piano off, typing): the notes end here, also in a MIDI take.
    const auto pianoReleaseAll = [&]() {
        midiTakeCloseAll();
        std::array<bool, kMaxTracks> touched{};
        for (std::size_t k = 0; k < kMaxTracks; ++k) {   // the pedal and the wheels the hand moved go back (a lane's value is left alone)
            applyPedal(k, false);
            MixerTrack* const pt = pianoMidiTrack(static_cast<int>(k));
            if (pt != nullptr) {
                if (liveCtl[k].bend != 8192) pt->midi->livePitchBend(8192);
                if (liveCtl[k].mod != 0) pt->midi->liveModWheel(0);
            }
            liveCtl[k].bend = 8192;
            liveCtl[k].mod = 0;
        }
        held.releaseWhere([](std::uint32_t) { return true; }, [&](std::size_t track, int pitch) {
            if (track < kMaxTracks) touched[track] = true;
            if (MixerTrack* t = pianoMidiTrack(static_cast<int>(track))) t->midi->liveNoteOff(static_cast<std::uint8_t>(pitch));
        });
        for (const int ti : pianoTargets) if (ti >= 0 && static_cast<std::size_t>(ti) < kMaxTracks) touched[static_cast<std::size_t>(ti)] = true;
        for (std::size_t k = 0; k < kMaxTracks; ++k) {
            if (touched[k]) if (MixerTrack* t = pianoMidiTrack(static_cast<int>(k))) t->midi->liveAllNotesOff();
        }
        pianoPressed.fill(-1);
    };
    // A controller that is gone (unplugged, or switched off) can no longer send its note-offs: its held notes end here.
    // (`id` = 0: every note held by an input that is not in `midiSources` any more.)
    releaseMidiHeldBy = [&](int id) {
        const auto gone = [&](std::uint32_t h) {
            if (h == HeldNotes::kKeyboard || h == HeldNotes::kUnknown) return false;
            if (id != 0) return h == static_cast<std::uint32_t>(id);
            for (const MidiSource& s : midiSources) if (midiIdOf(s) == h) return false;
            return true;
        };
        held.releaseWhere(gone, [&](std::size_t track, int pitch) {
            if (MixerTrack* t = pianoMidiTrack(static_cast<int>(track))) t->midi->liveNoteOff(static_cast<std::uint8_t>(pitch));
            midiTakeNoteOff(track, pitch);
        });
    };
    // The sources a MIDI track can pick, in the order the source button steps through them: every input, the computer
    // keyboard, then the controllers found. A source saved in the project that is not here now stays last.
    const auto midiSourceChoices = [&](const std::string& current) {
        std::vector<std::string> list{std::string(), std::string(TrackInput::kKeyboard)};
        for (const MidiSource& s : midiSources) list.push_back(s.name);
        if (std::find(list.begin(), list.end(), current) == list.end()) list.push_back(current);
        return list;
    };
    const auto midiSourceText = [&](const std::string& src) -> std::string {
        if (src.empty()) return "All inputs";
        if (src == TrackInput::kKeyboard) return "Computer keyboard";
        const bool found = std::any_of(midiSources.begin(), midiSources.end(), [&](const MidiSource& s) { return s.name == src; });
        if (!found) return src + " (not found)";
        const bool on = std::find(settings.midiControllers.begin(), settings.midiControllers.end(), src) != settings.midiControllers.end();
        return on ? src : src + " (off in Settings)";
    };
    // The inputs an audio track can pick, in the order of the device list: the app's own choice (settings.conf), then the
    // devices found, then the programs that play sound now ("app:Firefox"). An input saved in the project that is not here
    // now stays last. The lists are asked again each time the device list opens.
    std::vector<AudioInputDevice> audioInputs = listAudioInputs();
    std::vector<AudioProgram> audioPrograms;
    const auto audioDeviceChoices = [&](const std::string& current) {
        std::vector<std::string> list{std::string()};
        for (const AudioInputDevice& d : audioInputs) list.push_back(d.name);
        for (const AudioProgram& p : audioPrograms) {
            const std::string name = std::string(kProgramPrefix) + p.name;
            if (std::find(list.begin(), list.end(), name) == list.end()) list.push_back(name);
        }
        if (std::find(list.begin(), list.end(), current) == list.end()) list.push_back(current);
        return list;
    };
    const auto audioDeviceText = [&](const std::string& dev) -> std::string {
        if (isProgramDevice(dev)) return "Program: " + programNameOf(dev);
        if (dev.empty()) return settings.captureDevice == "default" ? std::string("Default input") : "Default input (" + settings.captureDevice + ")";
        for (const AudioInputDevice& d : audioInputs) if (d.name == dev) return d.name == "default" ? d.label : d.label + " [" + d.name + "]";
        return dev + " (not found)";
    };
    // What a track without an offset of its own uses, in ms (for the inspector): record_offset_ms= or the estimate.
    const auto defaultOffsetMs = [&]() -> int {
        if (settings.recordOffsetMs >= 0) return settings.recordOffsetMs;
        const double sr = std::max(1.0, static_cast<double>(engine.sampleRate()));
        return static_cast<int>(std::lround((static_cast<double>(engine.bufferFrames()) + 256.0) / sr * 1000.0));
    };
    // The name of the controller an event came from ("" when it is not known): what a track's source filter compares.
    const auto midiSourceOf = [&](int id) -> std::string {
        for (const MidiSource& s : midiSources) if (midiIdOf(s) == id) return s.name;
        return std::string();
    };
    const auto finishMidiRecording = [&]() {
        if (mtakes.empty()) return;
        midiTakeCloseAll();
        std::vector<MidiTake> done = std::move(mtakes);
        mtakes.clear();
        std::vector<SetMidiTracksInstancesCommand::Entry> entries;
        std::vector<std::string> saved;      // patterns made
        int lastTrack = -1;
        int lastClip = -1;
        bool playedAny = false;
        for (MidiTake& take : done) {
            if (take.notes.empty()) continue;   // (an armed track that took nothing: another source or channel)
            playedAny = true;
            MixerTrack* const mt = pianoMidiTrack(static_cast<int>(take.track));
            if (take.generation != projectGeneration || mt == nullptr) {
                toastState.push("The tracks changed during the take: the notes were thrown away.", aura::ui::ToastLevel::Warning);
                continue;
            }
            double end = 0.0;
            for (const MidiNote& n : take.notes) end = std::max(end, n.startBeat + n.durationBeats);
            const double stopBeat = std::max(0.0, midiTakeBeatNow() - take.startBeat);
            const double wantLen = std::max(1.0, std::ceil(std::max(end, stopBeat) - 1e-9));
            const std::uint32_t pid = patternStore.add(mt->track->name() + " take " + std::to_string(patternStore.count() + 1));
            if (pid == kNoPattern) {
                toastState.push("No room for more patterns: the notes were thrown away.", aura::ui::ToastLevel::Error);
                continue;
            }
            patternStore.pattern(pid).notesMutable() = std::move(take.notes);
            patternStore.publish(pid);
            browserState.sinceCards = 1000.0f;
            const std::vector<MidiClipInstance> before = mt->midi->instances();
            double room = std::numeric_limits<double>::max();   // up to the next clip
            bool inside = false;
            for (const MidiClipInstance& c : before) {
                if (take.startBeat >= c.startBeat && take.startBeat < c.endBeat()) inside = true;
                else if (c.startBeat > take.startBeat) room = std::min(room, c.startBeat - take.startBeat);
            }
            if (inside || room < 0.25) {
                toastState.push("A clip is in the way: the notes are saved as " + patternStore.name(pid) + " in the CLIPS list. Drag it onto a track.",
                                aura::ui::ToastLevel::Warning, 6.0f);
                continue;
            }
            std::vector<MidiClipInstance> after = before;
            after.push_back(MidiClipInstance{pid, take.startBeat, std::min(wantLen, room), 0.0});
            lastTrack = static_cast<int>(take.track);
            lastClip = static_cast<int>(before.size());
            saved.push_back(patternStore.name(pid));
            entries.push_back(SetMidiTracksInstancesCommand::Entry{mt->midi.get(), before, std::move(after)});
        }
        if (!playedAny) {
            toastState.push("No notes were played.", aura::ui::ToastLevel::Warning);
            return;
        }
        if (entries.empty()) return;
        undoStack.execute(std::make_unique<SetMidiTracksInstancesCommand>(std::move(entries), "Record MIDI"));   // (all tracks: one undo step)
        timelineState.selTrack = lastTrack;
        timelineState.selClip = lastClip;
        toastState.push(saved.size() == 1 ? "Recorded " + saved.front() : "Recorded " + std::to_string(saved.size()) + " MIDI takes");
    };

    // Starts one audio take per track in `tracks` (armed audio tracks). Tracks on the same input device share one
    // capture (each takes its own channels); the first armed track is the one monitored. Nothing starts when one device fails.
    const auto startAudioTakes = [&](const std::vector<int>& tracks, bool countIn) -> bool {
        namespace fs = std::filesystem;
        const std::size_t n = std::min(tracks.size(), kMaxAudioTakes);
        const std::string dirText = projectDir();
        const fs::path dir = dirText.empty() ? fs::path(".") : fs::path(dirText);
        std::error_code ec;
        std::vector<std::string> paths;
        for (std::size_t k = 0; k < n; ++k) {
            fs::path target;
            for (int i = 1; i < 1000; ++i) {   // never over an earlier take, nor the name of another take of this press
                target = fs::absolute(dir / (projectName + " take " + std::to_string(i) + ".wav"));
                if (!fs::exists(target, ec) && std::find(paths.begin(), paths.end(), target.string()) == paths.end()) break;
            }
            paths.push_back(target.string());
        }
        const auto trackInput = [&](std::size_t k) -> const TrackInput& { return mixer.trackAt(static_cast<std::size_t>(tracks[k])).input; };
        const auto recordInputOf = [&](std::size_t k) { return static_cast<RecordInput>(std::clamp(trackInput(k).audio, 0, 2)); };
        struct Group {
            std::string device;
            std::vector<std::size_t> members;   // indexes into `tracks`, the first opens the device
        };
        std::vector<Group> groups;
        for (std::size_t k = 0; k < n; ++k) {
            const std::string dev = trackInput(k).audioDevice.empty() ? settings.captureDevice : trackInput(k).audioDevice;   // (the track's own device, else the app's)
            const auto it = std::find_if(groups.begin(), groups.end(), [&](const Group& g) { return g.device == dev; });
            if (it != groups.end()) it->members.push_back(k);
            else groups.push_back(Group{dev, {k}});
        }
        for (std::size_t k = 0; k < kMaxAudioTakes; ++k) if (recSessions[k]) recSessions[k]->setMonitorRing(nullptr);
        for (std::size_t k = 0; k < n; ++k) sessionAt(k).setMonitorRing(trackInput(k).monitor ? &(*monitorRings)[k] : nullptr);
        std::vector<std::size_t> started;
        std::string err;
        bool ok = true;
        for (const Group& g : groups) {
            const std::size_t p = g.members.front();
            RecordConfig cfg;
            cfg.device = g.device;
            cfg.sampleRate = engine.sampleRate();
            cfg.input = recordInputOf(p);
            std::vector<RecordSession::Follower> followers;
            for (std::size_t m = 1; m < g.members.size(); ++m) {
                const std::size_t k = g.members[m];
                followers.push_back(RecordSession::Follower{recSessions[k].get(), paths[k], recordInputOf(k)});
            }
            if (!recSessions[p]->start(paths[p], cfg, err, followers)) { ok = false; break; }
            started.push_back(p);
        }
        if (!ok) {
            for (const std::size_t p : started) recSessions[p]->stop();
            for (const std::string& path : paths) fs::remove(path, ec);
            toastState.push(err, aura::ui::ToastLevel::Error);
            return false;
        }
        const double sr = static_cast<double>(engine.sampleRate());
        const std::size_t startFrame = transport.positionFrames();
        // The sound the input hears now was played about one output buffer ago and read about one period late:
        // the take is cut that much later at its start. The track's own offset sets it by hand, else
        // record_offset_ms= in settings.conf, else the estimate.
        const auto roundTripOf = [&](std::size_t k) -> std::size_t {
            const int own = trackInput(k).recordOffsetMs;
            if (own >= 0) return static_cast<std::size_t>(static_cast<double>(own) * 0.001 * sr);
            return settings.recordOffsetMs >= 0 ? static_cast<std::size_t>(static_cast<double>(settings.recordOffsetMs) * 0.001 * sr)
                                                : static_cast<std::size_t>(engine.bufferFrames()) + 256;
        };
        takes = {};
        timelineState.recTakes.clear();
        for (std::size_t k = 0; k < n; ++k) {
            ActiveTake& t = takes[k];
            t.active = true;
            t.path = paths[k];
            t.track = static_cast<std::size_t>(tracks[k]);
            t.trackPtr = mixer.trackAt(t.track).track.get();
            t.generation = projectGeneration;
            t.startFrame = startFrame;
            t.lastPos = startFrame;
            t.roundTrip = roundTripOf(k);
            t.monitor = trackInput(k).monitor;
            t.waitingPlay = countIn;
            rtAudioCtx.captureFrames[k] = countIn ? &recSessions[k]->framesCounter() : nullptr;   // (the audio thread reads them at the end of the count-in)
        }
        for (std::size_t k = n; k < kMaxAudioTakes; ++k) rtAudioCtx.captureFrames[k] = nullptr;
        for (const Group& g : groups) takes[g.members.front()].primary = true;
        if (!countIn && !transport.isPlaying()) transport.play();
        for (std::size_t k = 0; k < n; ++k) {
            if (!countIn) takes[k].skipFrames = static_cast<std::size_t>(recSessions[k]->frames()) + takes[k].roundTrip;   // (frames read before Play started)
            aura::ui::TimelineState::RecTake rec;
            rec.track = tracks[k];
            rec.startBeat = transport.framesToBeats(startFrame, sr);
            rec.peakBeats = transport.framesToBeats(RecordSession::kPeakFrames, sr);
            rec.peakSkip = countIn ? 0 : takes[k].skipFrames / RecordSession::kPeakFrames;
            timelineState.recTakes.push_back(std::move(rec));
        }
        return true;
    };
    // The Record button: an audio take on every armed audio track and a MIDI take on every armed MIDI track.
    const auto startRecording = [&]() {
        if (anyAudioTake() || !mtakes.empty() || renderJob != nullptr) return;
        const std::vector<int> ai = armedTracks(false);
        const std::vector<int> mi = armedTracks(true);
        if (ai.empty() && mi.empty()) {
            toastState.push("Arm a track first: click the red dot in its header.", aura::ui::ToastLevel::Warning);
            return;
        }
        const bool countIn = settings.countInBars > 0 && !transport.isPlaying();
        if (!ai.empty() && !startAudioTakes(ai, countIn)) return;
        if (!mi.empty()) {
            const double sr = static_cast<double>(engine.sampleRate());
            const std::size_t startFrame = transport.positionFrames();
            for (const int ti : mi) {
                MidiTake m;
                m.track = static_cast<std::size_t>(ti);
                m.generation = projectGeneration;
                m.startFrame = startFrame;
                m.lastPos = startFrame;
                m.startBeat = transport.framesToBeats(startFrame, sr);
                mtakes.push_back(std::move(m));
            }
            if (!countIn && !transport.isPlaying()) transport.play();
        }
        if (countIn) {   // clicks first; the audio thread starts the song after the last one
            const double sr = static_cast<double>(engine.sampleRate());
            const std::size_t beatFrames = transport.beatsToFrames(1.0, sr);
            const int bpb = std::max(1, static_cast<int>(std::lround(transport.beatsPerBar())));
            if (beatFrames == 0) {
                transport.play();
                for (std::size_t k = 0; k < kMaxAudioTakes; ++k) {
                    if (!takes[k].active) continue;
                    takes[k].waitingPlay = false;
                    takes[k].skipFrames = static_cast<std::size_t>(recSessions[k]->frames()) + takes[k].roundTrip;
                    if (k < timelineState.recTakes.size()) timelineState.recTakes[k].peakSkip = takes[k].skipFrames / RecordSession::kPeakFrames;
                }
            } else {
                rtAudioCtx.countInBeatFrames = beatFrames;
                rtAudioCtx.countInBeatsPerBar = bpb;
                rtAudioCtx.countInTotal = beatFrames * static_cast<std::size_t>(bpb) * static_cast<std::size_t>(settings.countInBars);
                rtAudioCtx.countInPos = 0;
                rtAudioCtx.countInActive.store(true, std::memory_order_release);
            }
        }
    };
    const auto finishRecording = [&]() {
        if (!anyAudioTake()) return;
        namespace fs = std::filesystem;
        // The devices first (ending one also ends the takes that follow it), then the takes that followed.
        for (std::size_t k = 0; k < kMaxAudioTakes; ++k) if (takes[k].active && takes[k].primary) recSessions[k]->stop();
        for (std::size_t k = 0; k < kMaxAudioTakes; ++k) if (takes[k].active) recSessions[k]->stop();
        timelineState.recTakes.clear();
        for (std::size_t k = 0; k < kMaxAudioTakes; ++k) rtAudioCtx.captureFrames[k] = nullptr;
        const std::uint64_t group = ++recordGroupCounter;
        std::size_t loading = 0;
        for (std::size_t k = 0; k < kMaxAudioTakes; ++k) {
            ActiveTake& take = takes[k];
            if (!take.active) continue;
            take.active = false;
            const std::uint64_t inFile = recSessions[k]->framesInFile();
            if (inFile <= take.skipFrames + 64) {
                std::error_code ec;
                fs::remove(take.path, ec);
                toastState.push("Nothing was recorded on " + fs::path(take.path).filename().string() + ".", aura::ui::ToastLevel::Warning);
                continue;
            }
            PendingDrop d;
            d.id = audioLoader.request(audioPool.normalise(take.path), engine.sampleRate());
            d.generation = take.generation;
            d.track = take.track;
            d.trackPtr = take.trackPtr;
            d.name = fs::path(take.path).filename().string();
            d.recorded = true;
            d.startFrame = take.startFrame;
            d.skipFrames = take.skipFrames;
            d.lostFrames = recSessions[k]->lostFrames();
            d.group = group;
            pendingDrops.push_back(std::move(d));
            ++loading;
        }
        if (loading > 0) {
            recordGroups[group].waiting = loading;
            toastState.push(loading == 1 ? "Loading the take..." : "Loading the takes...");
        }
    };

    // One UI frame, in order: devices and audio health, recording, live MIDI, layout and menus, panels (their edits
    // go through undoStack), project save / open, then snapshot and render.
    while (window.isValid()) {
        if (!window.pollEvents(pollTimeoutMs)) {
            // Closing the window with unsaved changes: the first request only warns; closing again
            // within a few seconds quits. (A render in progress is cancelled on the way out.)
            const bool unsaved = renderJob ? projectDirty : projectToJson(captureNow()) != savedJson;
            if (quitConfirmSec <= 0.0f && unsaved) {
                quitConfirmSec = 6.0f;
                window.cancelClose();
                toastState.push("Unsaved changes. Close the window again to quit without saving, or press Ctrl+S first.",
                                aura::ui::ToastLevel::Warning, 6.0f);
            } else {
                break;
            }
        }
        const std::uint64_t frameStartMs = SDL_GetTicks64();
        if (frameStartMs - midiScanMs >= 2000) {   // a controller plugged in or out shows up within a moment
            midiScanMs = frameStartMs;
            scanMidi();
        }
        if (frameStartMs - audioCheckMs >= 1000) {
            audioCheckMs = frameStartMs;
            if (engine.isRunning()) {
                const AlsaRtStats rt = engine.rtStats();
                const AudioTimingStats timing = engine.takeTimingStats();
                if (audioStatsAlways || rt.xruns != seenXruns || timing.lateBlocks > 0) {
                    const unsigned long long budgetUs =
                        1000000ull * engine.periodFrames() / std::max(1u, engine.sampleRate());
                    std::cerr << "Audio: xruns " << rt.xruns << " (+" << (rt.xruns - seenXruns) << "), suspends " << rt.suspends
                              << ", longest callback " << timing.maxCallbackUs << " us of " << budgetUs
                              << " us, late blocks " << timing.lateBlocks << '\n';
                }
                seenXruns = rt.xruns;
                reportedAudioError = 0;
            } else if (const int err = engine.lastError(); err != 0) {
                // The audio thread stopped on a write error and would stay silent. Say so once per
                // kind of error and try again; a device that is gone for good keeps failing here.
                if (err != reportedAudioError) {
                    std::cerr << "Audio stopped: " << snd_strerror(err) << " - retrying every second\n";
                    reportedAudioError = err;
                }
                engine.start();
            }
        }
        const double rawDtSec = (frameStartMs >= prevFrameMs)
        ? static_cast<double>(frameStartMs - prevFrameMs) * 0.001
        : 0.016;
        prevFrameMs = frameStartMs;
        const float dtSec = static_cast<float>(std::clamp(rawDtSec, 0.0, 0.1));
        ClapPluginInstance::pumpAll();   // plugin timers, callbacks and windows being closed
        if (const std::uint32_t lg = ClapPluginInstance::latencyGeneration(); lg != latencySeen) {
            latencySeen = lg;
            mixer.updateAllLatencies();   // a plugin changed its latency: add the chains up again
        }
        // The red dot in a track header: arm that track or disarm it (any number of tracks, up to kMaxAudioTakes audio ones).
        if (timelineState.armRequest >= 0) {
            const std::size_t ai = static_cast<std::size_t>(timelineState.armRequest);
            timelineState.armRequest = -1;
            if (ai < mixer.trackCount() && !mixer.trackAt(ai).isRemoved()) {
                MixerTrack& t = mixer.trackAt(ai);
                if (anyAudioTake() || !mtakes.empty()) {
                    toastState.push("Stop recording first.", aura::ui::ToastLevel::Warning);
                } else if (!t.recArm && !t.isMidi() && armedTracks(false).size() >= kMaxAudioTakes) {
                    toastState.push("At most " + std::to_string(kMaxAudioTakes) + " audio tracks can record at once.", aura::ui::ToastLevel::Warning);
                } else {
                    t.recArm = !t.recArm;
                }
            }
        }
        // The count-in is over (the audio thread started the song): now it is known how much of each file to leave out.
        const bool countingIn = rtAudioCtx.countInActive.load(std::memory_order_acquire);
        if (!countingIn) {
            for (std::size_t k = 0; k < kMaxAudioTakes; ++k) {
                if (!takes[k].active || !takes[k].waitingPlay) continue;
                takes[k].skipFrames = static_cast<std::size_t>(rtAudioCtx.captureFramesAtPlay[k].load(std::memory_order_relaxed)) + takes[k].roundTrip;
                takes[k].waitingPlay = false;
                if (k < timelineState.recTakes.size()) timelineState.recTakes[k].peakSkip = takes[k].skipFrames / RecordSession::kPeakFrames;   // (the count-in is not part of the clip)
            }
        }
        // The audio takes: the waveforms so far for the timeline, and when to end them.
        if (anyAudioTake()) {
            bool inputFailed = false;
            std::size_t first = kMaxAudioTakes;
            for (std::size_t k = 0; k < kMaxAudioTakes; ++k) {
                if (!takes[k].active) continue;
                if (first == kMaxAudioTakes) first = k;
                if (k < timelineState.recTakes.size()) recSessions[k]->copyPeaksFrom(timelineState.recTakes[k].peaks.size(), timelineState.recTakes[k].peaks);
                inputFailed = inputFailed || recSessions[k]->failed();
            }
            const std::size_t pos = transport.positionFrames();
            if (inputFailed) {
                toastState.push("An input stopped. What was recorded is kept.", aura::ui::ToastLevel::Error);
                finishRecording();
            } else if (takes[first].generation != projectGeneration || renderJob != nullptr) {
                finishRecording();   // (tracks moved or another project opened: the takes are saved as files, the clips may not fit)
            } else if (countingIn || takes[first].waitingPlay) {
                // (the clicks are playing: nothing to end yet)
            } else if (!transport.isPlaying()) {
                finishRecording();   // Stop or Pause
            } else if (pos + 2048 < takes[first].lastPos) {
                toastState.push("Recording stopped: the playhead jumped back (loop or seek).", aura::ui::ToastLevel::Info);
                finishRecording();
            } else {
                for (ActiveTake& t : takes) if (t.active) t.lastPos = pos;
            }
        }

        // The MIDI takes end with the playback, like the audio takes.
        if (!mtakes.empty()) {
            const std::size_t pos = transport.positionFrames();
            if (mtakes.front().generation != projectGeneration || renderJob != nullptr) {
                finishMidiRecording();
            } else if (countingIn) {
                // (the clicks are playing)
            } else if (!transport.isPlaying()) {
                finishMidiRecording();
            } else if (pos + 2048 < mtakes.front().lastPos) {
                toastState.push("Recording stopped: the playhead jumped back (loop or seek).", aura::ui::ToastLevel::Info);
                finishMidiRecording();
            } else {
                for (MidiTake& m : mtakes) m.lastPos = pos;
            }
        }

        // The MIDI takes as growing clips on their tracks.
        timelineState.midiRecTakes.clear();
        for (const MidiTake& m : mtakes) {
            timelineState.midiRecTakes.push_back(aura::ui::TimelineState::MidiRecTake{static_cast<int>(m.track), m.startBeat, m.notes});
        }

        // Knob moves recorded into armed lanes: collect them while playing, put them into the lanes when playback stops.
        autoRecorder.drain(mixer);
        {
            const bool playingNow = transport.isPlaying();
            if (recWasPlaying && !playingNow && autoRecorder.hasTakes()) (void)autoRecorder.finish(mixer, undoStack);
            recWasPlaying = playingNow;
        }

        aura::ui::MouseInputState mouse = window.mouseState();
        mixer.setHandDown(mouse.leftDown);   // (for automation lanes recording in Touch mode)
        mixer.setAutoRecord(timelineState.autoRecord);   // (the AUTO button)

        // Computer keyboard as a piano. Key-ups are always handled (a note never hangs); key-downs only while it is on.
        window.setPianoKeys(pianoKeysOn);
        {
            if (pianoKeysOn && window.textInputActive()) pianoReleaseAll();   // typing in a text box: no notes
            {
                // The armed MIDI tracks get the notes (keys and controllers), otherwise the selected one.
                const int sel = timelineState.selTrack;
                std::vector<int> want = armedTracks(true);
                if (want.empty() && pianoMidiTrack(sel) != nullptr) want.push_back(sel);
                if (want != pianoTargets) { pianoReleaseAll(); pianoTargets = std::move(want); }   // other tracks: the old ones let go
            }
            if (pianoKeysOn) pianoBase = std::clamp(pianoBase + 12 * mouse.pianoOctave, 12, 96);
            for (int e = 0; e < mouse.pianoKeyCount; ++e) {
                const int v = mouse.pianoKeys[e];
                const std::size_t idx = static_cast<std::size_t>(std::abs(v) - 1);
                if (idx >= pianoPressed.size()) continue;
                if (v > 0) {
                    const int note = pianoBase + static_cast<int>(idx);
                    if (pianoKeysOn && pianoPressed[idx] < 0 && note <= 127) {
                        for (const int ti : pianoTargets) {
                            MixerTrack* t = pianoMidiTrack(ti);
                            if (t == nullptr || !t->input.acceptsMidi(TrackInput::kKeyboard, -1)) continue;   // (a track may take another source only)
                            if (!held.press(static_cast<std::size_t>(ti), note, HeldNotes::kKeyboard)) continue;
                            pianoPressed[idx] = note;
                            t->midi->liveNoteOn(static_cast<std::uint8_t>(note), 100);
                            midiTakeNoteOn(static_cast<std::size_t>(ti), note, 100);
                        }
                    }
                } else if (pianoPressed[idx] >= 0) {
                    const int note = pianoPressed[idx];
                    held.release(note, [](std::uint32_t h) { return h == HeldNotes::kKeyboard; }, [&](std::size_t track) {
                        if (MixerTrack* t = pianoMidiTrack(static_cast<int>(track))) t->midi->liveNoteOff(static_cast<std::uint8_t>(note));
                        midiTakeRelease(track, note);
                    });
                    pianoPressed[idx] = -1;
                }
            }
            // The Tab key is the sustain pedal of the computer keyboard (its release always counts).
            if (mouse.pianoPedal != 0) {
                for (const int ti : pianoTargets) {
                    const MixerTrack* pt = pianoMidiTrack(ti);
                    if (mouse.pianoPedal < 0) applyPedal(static_cast<std::size_t>(ti), false);
                    else if (pianoKeysOn && pt != nullptr && pt->input.acceptsMidi(TrackInput::kKeyboard, -1)) applyPedal(static_cast<std::size_t>(ti), true);
                }
            }
            // Controllers (any number): notes with their own velocity; "all notes off" lets go of everything.
            MidiEvent me;
            while (midiIn.popEvent(me)) {
                const std::size_t pitch = me.data1 & 0x7Fu;
                const std::uint32_t holder = me.source != 0 ? static_cast<std::uint32_t>(me.source) : HeldNotes::kUnknown;
                if (me.type == MidiEventType::ControlChange && (me.data1 == 123 || me.data1 == 120)) {
                    pianoReleaseAll();
                } else if (me.type == MidiEventType::NoteOff) {
                    // (only the controller that holds the note lets go of it)
                    held.release(static_cast<int>(pitch),
                                 [&](std::uint32_t h) { return h != HeldNotes::kKeyboard && (h == HeldNotes::kUnknown || me.source == 0 || h == holder); },
                                 [&](std::size_t track) {
                                     if (MixerTrack* t = pianoMidiTrack(static_cast<int>(track))) t->midi->liveNoteOff(static_cast<std::uint8_t>(pitch));
                                     midiTakeRelease(track, static_cast<int>(pitch));
                                 });
                } else {
                    // Every target track whose source and channel settings take this event gets it.
                    const std::string source = pianoTargets.empty() ? std::string() : midiSourceOf(me.source);
                    for (const int ti : pianoTargets) {
                        MixerTrack* t = pianoMidiTrack(ti);
                        if (t == nullptr || !t->input.acceptsMidi(source, me.channel)) continue;
                        const std::size_t track = static_cast<std::size_t>(ti);
                        if (me.type == MidiEventType::NoteOn) {
                            if (!held.press(track, static_cast<int>(pitch), holder)) continue;
                            t->midi->liveNoteOn(static_cast<std::uint8_t>(pitch), me.data2);
                            midiTakeNoteOn(track, static_cast<int>(pitch), me.data2);
                        } else if (me.type == MidiEventType::ControlChange && me.data1 == 64) {
                            // The pedal, the pitch wheel and the mod wheel go to the track's synth (live only: not recorded as data).
                            applyPedal(track, me.data2 >= 64);
                        } else if (me.type == MidiEventType::ControlChange && me.data1 == 1) {
                            liveCtl[track].mod = me.data2;
                            t->midi->liveModWheel(me.data2);
                        } else if (me.type == MidiEventType::PitchBend) {
                            liveCtl[track].bend = static_cast<int>(me.data1) | (static_cast<int>(me.data2) << 7);
                            t->midi->livePitchBend(liveCtl[track].bend);
                        }
                    }
                }
            }
        }

        // Detect any fresh mouse motion, click/release, or wheel input
        const bool hadMouseDelta =
            (mouse.x != prevMouseX) || (mouse.y != prevMouseY);
        const bool anyInputEvent =
            mouse.leftDown || mouse.leftPressed || mouse.leftReleased ||
            (std::fabs(mouse.wheelX) > 0.0f) || (std::fabs(mouse.wheelY) > 0.0f) ||
            mouse.rightPressed || mouse.deletePressed ||
            mouse.text[0] != '\0' || mouse.backspaceKey || mouse.deleteKey || mouse.leftKey ||
            mouse.rightKey || mouse.homeKey || mouse.endKey || mouse.enterKey ||
            hadMouseDelta;

        if (anyInputEvent || detachedMixer.hadInput() || rollWindow.hadInput() || osPopup.hadInput()) activeHoldUntilMs = frameStartMs + kInputHoldMs;

        const aura::ui::MainLayout layout = aura::ui::computeMainLayout(
            std::max(1, window.drawableWidth()),
            std::max(1, window.drawableHeight()),
            !panelState.allFloating(),   // with every tab floating the bottom panel is gone: the timeline gets the height
            panelState.customHeightPx,
            panelState.collapsed,
            true,
            leftPanelState.customWidthPx,
            leftPanelState.collapsed,
            rightPanelState.customWidthPx,
            rightPanelState.collapsed,
            leftPanelState.floating,
            rightPanelState.floating
        );

        // Folded by lack of space, not by the user.
        const bool leftAutoFolded = layout.leftCollapsed && !leftPanelState.collapsed;
        const bool rightAutoFolded = layout.rightCollapsed && !rightPanelState.collapsed;
        const bool bottomAutoFolded = layout.collapsed && !panelState.collapsed && !panelState.allFloating();

        const aura::ui::TransportButtonRects transportButtons =
            aura::ui::TransportIndicator::computeButtonRects(
                layout.transport,
                std::max(1, window.drawableWidth()),
                std::max(1, window.drawableHeight())
            );

        // Settings dropdown gets the input first. While it is open, and until the button that
        // closed it is released, everything else sees no mouse or keys.
        // Toasts: age them; a click on an error toast dismisses it and goes no further.
        if (aura::ui::ToastWidget::update(toastState, mouse, dtSec, std::max(1, window.drawableWidth()),
                                          std::max(1, window.drawableHeight()), renderer.font())) {
            mouse.leftPressed = mouse.leftDown = mouse.leftDoubleClicked = false;
        }
        rtAudioCtx.clickFollowsSound.store(settings.clickFollowsSound, std::memory_order_relaxed);
        for (std::size_t k = 0; k < kMaxAudioTakes; ++k) {   // (an input is only read while its take is open)
            (*monitorRings)[k].setEnabled(takes[k].active && takes[k].monitor);
        }
        const aura::ui::MouseInputState rawMouse = mouse;
        const bool settingsWasOpen = settingsState.open;
        if (aura::ui::SettingsDropdown::update(settingsState, rawMouse, transportButtons.settings,
                                               std::max(1, window.drawableWidth()), settings)) {
            window.setTargetFps(static_cast<std::uint32_t>(settings.maxFps));
            aura::ui::theme::setTheme(static_cast<aura::ui::theme::ThemeId>(settings.theme));
            // A controller switched off in the box is disconnected; one switched on is connected by the scan.
            for (const std::string& old : midiPrevChosen) {
                if (std::find(settings.midiControllers.begin(), settings.midiControllers.end(), old) != settings.midiControllers.end()) continue;
                for (const MidiSource& s : midiSources) {
                    if (s.name == old) {
                        (void)midiPorts.disconnect(s);
                        releaseMidiHeldBy(midiIdOf(s));
                    }
                }
            }
            midiPrevChosen = settings.midiControllers;
            scanMidi();
            if (!settings.save(settingsPath)) {
                std::cerr << "Could not save settings to " << settingsPath << '\n';
                toastState.push("Could not save the settings.", aura::ui::ToastLevel::Warning);
            }
        }
        // The theme button: one click, next theme. A click that only closed the dropdown does not count.
        if (rawMouse.leftPressed && !settingsWasOpen && !settingsState.open &&
            transportButtons.theme.w > 0.0f &&
            aura::ui::pointInRect(transportButtons.theme, rawMouse.x, rawMouse.y)) {
            settings.theme = (settings.theme + 1) % aura::ui::theme::kThemeCount;
            aura::ui::theme::setTheme(static_cast<aura::ui::theme::ThemeId>(settings.theme));
            if (!settings.save(settingsPath)) {
                std::cerr << "Could not save settings to " << settingsPath << '\n';
                toastState.push("Could not save the settings.", aura::ui::ToastLevel::Warning);
            }
        }
        // Render...: one click starts it, another cancels it. A click that only closed the dropdown does not count.
        if (rawMouse.leftPressed && !settingsWasOpen && !settingsState.open && transportButtons.render.w > 0.0f &&
            aura::ui::pointInRect(transportButtons.render, rawMouse.x, rawMouse.y)) {
            toggleRender();
        }
        if (renderJob && !renderJob->step(0.008)) {   // finished: put the live audio back, say how it went
            const bool ok = renderJob->ok();
            const std::string err = renderJob->error();
            renderJob.reset();
            restoreLiveAudio();
            if (ok) toastState.push("Rendered " + renderFile, aura::ui::ToastLevel::Info, 6.0f);
            else toastState.push("Render failed: " + err, aura::ui::ToastLevel::Error);
            aura::ui::BrowserWidget::rescan(browserState);
        }
        const bool blockInput = renderJob != nullptr || settingsWasOpen || settingsState.open ||
            projectDialog.mode != aura::ui::ProjectDialogState::Mode::None ||
            (settingsHoldsMouse && (rawMouse.leftDown || rawMouse.leftReleased));
        settingsHoldsMouse = blockInput && rawMouse.leftDown;
        if (blockInput) {
            mouse = aura::ui::MouseInputState{};
            mouse.x = -10000.0f;
            mouse.y = -10000.0f;
        }

        // Save As (Ctrl+Shift+S) and Open (Ctrl+O): a box in the middle of the window that owns the
        // mouse and keyboard until it is closed.
        {
            using PD = aura::ui::ProjectDialog;
            using PDMode = aura::ui::ProjectDialogState::Mode;
            const bool typingElsewhere = timelineState.renameTrack >= 0 || browserState.editCard >= 0 || timelineState.autoPickTrack >= 0 ||
                                         inspectorState.editField != aura::ui::InspectorState::None;
            if (projectDialog.mode == PDMode::None) {
                if (renderJob == nullptr && !settingsState.open && !typingElsewhere) {
                    if (rawMouse.saveAsPressed) {
                        PD::openSaveAs(projectDialog, projectDir().empty() ? std::string(".") : projectDir(),
                                       projectPath.empty() ? std::string("untitled") : projectName);
                    } else if (rawMouse.openPressed) {
                        PD::openOpen(projectDialog, PD::scan({projectDir(), browserState.root}));
                    }
                }
            } else {
                PD::update(projectDialog, rawMouse, renderer.font(), window.drawableWidth(), window.drawableHeight());
            }
            const bool wantTyping = projectDialog.mode == PDMode::SaveAs;
            if (wantTyping != projectDialogTyping) {
                projectDialogTyping = wantTyping;
                window.setTextInput(wantTyping);
            }
        }

        // Menus from the main window open in it, or as their own window when the setting says so
        // (and SDL can place windows). `menuJustOpened`: the click that opened it is not a click away.
        bool menuJustOpened = false;
        // The menu in its own window at a main-window position, if the setting asks for it and it can be
        // done. KWin keeps a menu window on the display most of the main window is on, so a point on the
        // part of the window that hangs over the other display does not count.
        const auto tryOpenOsMenu = [&](float x, float y) {
            int sx = 0, sy = 0;
            if (settings.menusOwnWindow && window.screenPoint(x, y, sx, sy) &&
                aura::ui::OsPopupMenu::displayAt(sx, sy) == window.displayIndex() && osPopup.open(sx, sy)) {
                trackMenuInOs = true;
                aura::ui::PopupMenu::openAt(trackMenuState, osPopup.anchorX(), osPopup.anchorY());
                return true;
            }
            return false;
        };
        const auto openMainMenu = [&](float x, float y) {
            menuJustOpened = true;
            if (!tryOpenOsMenu(x, y)) {
                trackMenuInOs = false;
                aura::ui::PopupMenu::openAt(trackMenuState, x, y);
            }
        };

        // A right-click on a track name opens the track menu at the mouse.
        if (timelineState.menuTrack >= 0) {
            if (!settingsState.open) {
                trackMenuRegion = false;
                trackMenuRoll = false;
                trackMenuDevice = false;
                trackMenuConfirm = false;
                trackMenuFromMixer = false;
                openMainMenu(timelineState.menuX, timelineState.menuY);
            }
            timelineState.menuTrack = -1;
        }
        // A right-click on a strip of the docked mixer: the same menu, in the main window.
        if (mixerState.menuTrack >= 0) {
            if (!settingsState.open && static_cast<std::size_t>(mixerState.menuTrack) < mixer.trackCount()) {
                timelineState.selTrack = mixerState.menuTrack;
                trackMenuRegion = false;
                trackMenuRoll = false;
                trackMenuDevice = false;
                trackMenuConfirm = false;
                trackMenuFromMixer = true;
                openMainMenu(mixerState.menuX, mixerState.menuY);
            }
            mixerState.menuTrack = -1;
        }
        // ... and on a strip of the mixer's own window: the menu gets a window of its own, because
        // the main window cannot draw outside itself. No screen position (native Wayland): no menu.
        {
            int osTrack = -1, osX = 0, osY = 0;
            if (detachedMixer.takeMenuRequest(osTrack, osX, osY) && !settingsState.open &&
                static_cast<std::size_t>(osTrack) < mixer.trackCount() && osPopup.open(osX, osY)) {
                timelineState.selTrack = osTrack;
                trackMenuRegion = false;
                trackMenuRoll = false;
                trackMenuDevice = false;
                trackMenuConfirm = false;
                trackMenuInOs = true;
                trackMenuFromMixer = true;
                aura::ui::PopupMenu::openAt(trackMenuState, osPopup.anchorX(), osPopup.anchorY());
            }
        }
        // The roll's pattern as far as the menu needs it (the roll's own lookup comes later in the frame).
        const MidiPattern* rollMenuPattern =
            (rollTarget.open && patternStore.valid(rollTarget.patternId)) ? &patternStore.pattern(rollTarget.patternId) : nullptr;
        // A right-click on empty grid of the piano roll: in the main window's roll (docked or floating
        // inside it) or in the roll's own window (no menu there when SDL cannot place windows).
        if (rollMenuOsReq) {
            rollMenuOsReq = false;
            if (!settingsState.open && rollMenuPattern != nullptr && osPopup.open(rollMenuSX, rollMenuSY)) {
                trackMenuRegion = false;
                trackMenuRoll = true;
                trackMenuDevice = false;
                trackMenuConfirm = false;
                trackMenuInOs = true;
                trackMenuFromMixer = false;
                menuJustOpened = true;
                aura::ui::PopupMenu::openAt(trackMenuState, osPopup.anchorX(), osPopup.anchorY());
            }
        }
        if (rollState.menuRequest) {
            rollState.menuRequest = false;
            if (!settingsState.open && rollMenuPattern != nullptr) {
                rollMenuAtX = rollState.menuX;
                rollMenuAtY = rollState.menuY;
                trackMenuRegion = false;
                trackMenuRoll = true;
                trackMenuDevice = false;
                trackMenuConfirm = false;
                trackMenuFromMixer = false;
                openMainMenu(rollState.menuX, rollState.menuY);
            }
        }
        // The device button of an audio track was clicked: the list of inputs (and of the programs playing sound) opens at the mouse.
        if (deviceMenuRequest) {
            deviceMenuRequest = false;
            if (!settingsState.open && deviceMenuTrack < mixer.trackCount() && !mixer.trackAt(deviceMenuTrack).isRemoved() &&
                !mixer.trackAt(deviceMenuTrack).isMidi()) {
                const std::string current = mixer.trackAt(deviceMenuTrack).input.audioDevice;
                audioInputs = listAudioInputs();
                audioPrograms = listAudioPrograms();
                deviceMenuNames = audioDeviceChoices(current);
                deviceMenuLabels.clear();
                deviceMenuLabels.reserve(deviceMenuNames.size());
                for (const std::string& n : deviceMenuNames) deviceMenuLabels.push_back(audioDeviceText(n));
                deviceMenuItems.clear();
                bool firstProgram = true;
                for (std::size_t i = 0; i < deviceMenuNames.size(); ++i) {
                    aura::ui::PopupMenuItem item;
                    item.label = deviceMenuLabels[i].c_str();
                    item.checked = deviceMenuNames[i] == current;
                    item.id = kDeviceBase + static_cast<int>(i);
                    if (isProgramDevice(deviceMenuNames[i]) && firstProgram) {   // a line between the devices and the programs
                        item.separatorAbove = true;
                        firstProgram = false;
                    }
                    deviceMenuItems.push_back(item);
                }
                trackMenuRegion = false;
                trackMenuRoll = false;
                trackMenuConfirm = false;
                trackMenuFromMixer = false;
                trackMenuDevice = true;
                openMainMenu(deviceMenuX, deviceMenuY);
            }
        }
        // A right-click on the ruler or empty lane space opens the region menu.
        if (timelineState.menuRegion) {
            if (!settingsState.open) {
                trackMenuRegion = true;
                trackMenuRoll = false;
                trackMenuDevice = false;
                trackMenuConfirm = false;
                trackMenuFromMixer = false;
                openMainMenu(timelineState.menuX, timelineState.menuY);
            }
            timelineState.menuRegion = false;
        }

        // "+ Track" menu. Same rule as the settings box: while it is open, and until the click
        // that closed it is released, nothing else sees the mouse.
        if (settingsState.open) aura::ui::PopupMenu::close(trackMenuState);
        if (!trackMenuInOs && osPopup.isOpen()) osPopup.close();   // another menu took over
        const bool trackMenuFull = mixer.trackCount() >= kMaxTracks;
        const bool haveSelTrack = timelineState.selTrack >= 0 &&
            static_cast<std::size_t>(timelineState.selTrack) < mixer.trackCount() &&
            !mixer.trackAt(static_cast<std::size_t>(timelineState.selTrack)).isRemoved();

        // The colour list: a submenu of "Colour".
        std::array<aura::ui::PopupMenuItem, aura::ui::kTrackColourCount> colourItems{};
        if (haveSelTrack) {
            const std::uint8_t current = mixer.trackAt(static_cast<std::size_t>(timelineState.selTrack)).colour;
            for (std::size_t k = 0; k < aura::ui::kTrackColourCount; ++k) {
                colourItems[k] = aura::ui::PopupMenuItem{
                    aura::ui::kTrackColourNames[k], true, current == k, k > 0, aura::ui::kTrackColours[k],
                    false, kColourBase + static_cast<int>(k)};
            }
        }
        // Removing a track with clips on it asks first, because removing a track also clears the
        // undo history. An empty track goes at once.
        bool selTrackHasClips = false;
        if (haveSelTrack) {
            const MixerTrack& t = mixer.trackAt(static_cast<std::size_t>(timelineState.selTrack));
            selTrackHasClips = t.isMidi() ? !t.midi->instances().empty() : !t.track->clips().empty();
        }

        // Collapse / expand all: for the two menus that offer it.
        bool anyTrackOpen = false, anyTrackFolded = false;
        for (std::size_t i = 0; i < mixer.trackCount(); ++i) {
            if (mixer.trackAt(i).isRemoved()) continue;
            (mixer.trackAt(i).collapsed ? anyTrackFolded : anyTrackOpen) = true;
        }
        const auto setAllCollapsed = [&](bool fold) {
            for (std::size_t i = 0; i < mixer.trackCount(); ++i) mixer.trackAt(i).collapsed = fold;
        };

        // The items of one list of the menu.
        using MenuItemArray = std::array<aura::ui::PopupMenuItem, aura::ui::PopupMenu::kMaxItems>;
        if (!haveSelTrack) trackMenuConfirm = false;
        MenuItemArray menuItems{};
        std::size_t menuCount = 0;
        // The question before removing a track that has clips. Also used by the "- Track" button below,
        // which opens the menu after this list was built (else one frame of the main list shows first).
        const auto fillConfirmItems = [&]() {
            menuItems[0] = {"Can't be undone", false};
            menuItems[1] = {"Remove track", true, false, false, {}, false, kRemoveConfirm};
            menuItems[2] = {"Cancel", true, false, false, {}, false, kRemoveCancel};
            menuCount = 3;
        };
        if (trackMenuDevice) {
            menuCount = 0;   // (this menu's items are deviceMenuItems)
        } else if (trackMenuRoll) {
            bool anySel = false;
            if (rollMenuPattern != nullptr) {
                for (const MidiNote& n : rollMenuPattern->notes()) anySel = anySel || n.selected;
            }
            const bool have = rollMenuPattern != nullptr;
            menuItems[0] = {"Paste", have && !rollState.clipboard.empty(), false, false, {}, false, kRollPaste};
            menuItems[1] = {"Select all", have && !rollMenuPattern->notes().empty(), false, false, {}, false, kRollSelectAll};
            menuItems[2] = {"Deselect", anySel, false, false, {}, false, kRollDeselect};
            menuItems[3] = {"Copy", anySel, false, false, {}, true, kRollCopy};
            menuItems[4] = {"Cut", anySel, false, false, {}, false, kRollCut};
            menuItems[5] = {"Delete", anySel, false, false, {}, false, kRollDelete};
            menuCount = 6;
        } else if (trackMenuRegion) {
            const aura::ui::TimelineState& ts = timelineState;
            menuItems[0] = {"Add loop from selection", ts.hasSel, false, false, {}, false, kAddLoop};
            menuItems[1] = {"Loop on", ts.hasLoop, ts.hasLoop && ts.loopOn, false, {}, false, kLoopToggle};
            menuItems[2] = {"Remove loop", ts.hasLoop, false, false, {}, false, kRemoveLoop};
            menuItems[3] = {"Clear selection", ts.hasSel, false, false, {}, true, kClearSel};
            menuItems[4] = {"Collapse all tracks", anyTrackOpen, false, false, {}, true, kRegionCollapseAll};
            menuItems[5] = {"Expand all tracks", anyTrackFolded, false, false, {}, false, kRegionExpandAll};
            menuCount = 6;
        } else if (trackMenuConfirm) {
            fillConfirmItems();
        } else {
            menuItems[kAddAudio] = {"Add audio track", !trackMenuFull};
            menuItems[kAddMidi] = {"Add MIDI track", !trackMenuFull};
            menuItems[kDuplicate] = {"Duplicate track", haveSelTrack && !trackMenuFull, false, false, {}, true};
            menuItems[kRename] = {"Rename", haveSelTrack};
            menuItems[kColour] = {"Colour", haveSelTrack};
            menuItems[kColour].children = colourItems;
            menuItems[kRemove] = {"Remove track", haveSelTrack, false, false, {}, true};
            menuItems[kCollapseAll] = {"Collapse all tracks", anyTrackOpen, false, false, {}, true};
            menuItems[kExpandAll] = {"Expand all tracks", anyTrackFolded};
            menuCount = 8;
        }
        std::span<const aura::ui::PopupMenuItem> trackMenuItems = trackMenuDevice
            ? std::span<const aura::ui::PopupMenuItem>(deviceMenuItems)
            : std::span<const aura::ui::PopupMenuItem>(menuItems.data(), menuCount);
        const bool trackMenuWasOpen = trackMenuState.open;
        const bool trackMenuWasAtCursor = trackMenuState.atCursor;
        // "+ Track" with the setting on: the menu hangs under the button as a window of its own. (Without it,
        // or where that cannot be done, PopupMenu::update opens the in-app one below.)
        if (mouse.leftPressed && !trackMenuState.open && !settingsState.open) {
            const aura::ui::RectPx addBtn = aura::ui::TimelineWidget::addButtonRect(layout.timeline);
            if (addBtn.w > 0.0f && aura::ui::pointInRect(addBtn, mouse.x, mouse.y)) {
                trackMenuRegion = false;
                trackMenuRoll = false;
                trackMenuDevice = false;
                trackMenuConfirm = false;
                trackMenuFromMixer = false;
                if (tryOpenOsMenu(addBtn.x, addBtn.y + addBtn.h)) menuJustOpened = true;
            }
        }
        // In its own window the menu works in display coordinates, with that window's mouse.
        // A click on another window (the pointer grab can fail, e.g. under XWayland) closes the menu.
        // The menu's mouse is read once per frame (it tracks which presses are new). A press that lands
        // on the menu itself is a click on the menu, whichever window the event was sent to.
        const bool osMenuOpen = trackMenuInOs && osPopup.isOpen();
        const aura::ui::MouseInputState popupMouse = osMenuOpen ? osPopup.mouse(rawMouse) : aura::ui::MouseInputState{};
        if (osMenuOpen && !menuJustOpened &&
            (rawMouse.leftPressed || rawMouse.rightPressed || detachedMixer.pressedLastFrame() || rollWindowPressed)) {
            bool onMenu = false;
            const aura::ui::PopupMenu::Layout menuLayout = aura::ui::PopupMenu::computeLayout(
                trackMenuState, aura::ui::PopupMenu::anchorFor(trackMenuState, aura::ui::TimelineWidget::addButtonRect(layout.timeline)),
                trackMenuItems, osPopup.displayW(), osPopup.displayH(), renderer.font());
            for (int d = 0; d < menuLayout.depth; ++d) {
                onMenu = onMenu || aura::ui::pointInRect(menuLayout.panel[static_cast<std::size_t>(d)], popupMouse.x, popupMouse.y);
            }
            if (!onMenu) aura::ui::PopupMenu::close(trackMenuState);
        }
        const bool menuInOs = trackMenuInOs && osPopup.isOpen();
        int trackChoice = aura::ui::PopupMenu::update(
            trackMenuState, menuInOs ? popupMouse : mouse,
            aura::ui::TimelineWidget::addButtonRect(layout.timeline),
            trackMenuItems,
            menuInOs ? osPopup.displayW() : window.drawableWidth(),
            menuInOs ? osPopup.displayH() : window.drawableHeight(),
            renderer.font());
        if (menuInOs) osPopup.endInput();

        // "Track N" / "MIDI N" with the lowest N no track uses yet.
        const auto freeTrackName = [&](const char* prefix) {
            for (std::size_t n = 1;; ++n) {
                const std::string name = std::string(prefix) + std::to_string(n);
                bool used = false;
                for (std::size_t i = 0; i < mixer.trackCount() && !used; ++i) {
                    const MixerTrack& t = mixer.trackAt(i);
                    used = !t.isRemoved() && t.track != nullptr && t.track->name() == name;
                }
                if (!used) return name;
            }
        };

        // Everything in the UI that points at a track by its number or is in the middle of a mouse or
        // keyboard action on one. Used when the track list changes.
        const auto clearTrackEditing = [&]() {
            timelineState.selClip = -1;
            timelineState.hoverTrack = -1;
            timelineState.hoverClip = -1;
            timelineState.drag = aura::ui::TimelineState::Drag::None;
            timelineState.dragSrcTrack = -1;
            timelineState.dragSrcClip = -1;
            timelineState.dragCurTrack = -1;
            timelineState.dragBefore.clear();
            timelineState.midiBefore.clear();
            timelineState.dragLists.clear();
            timelineState.dragChanged = false;
            timelineState.openRollTrack = -1;
            timelineState.openRollClip = -1;
            timelineState.renameRequest = -1;
            timelineState.renameTrack = -1;
            browserState.editCard = -1;
            inspectorState.editField = aura::ui::InspectorState::None;
            inspectorState.drag = 0;
            inspectorTyping = false;
            window.setTextInput(false);
            mixerState.drag = aura::ui::MixerState::Drag::None;
            mixerState.activeTrack = 0;
        };
        // Called when "add track" is done, undone or redone.
        const auto trackListChanged = [&](std::size_t index, bool added) {
            clearTrackEditing();
            if (added) {
                timelineState.selTrack = static_cast<int>(index);   // the new track
                timelineState.targetScrollY = 1.0e9f;               // update() clamps it: glide to it
            } else {
                ++projectGeneration;   // tracks after this one moved down
                if (timelineState.selTrack == static_cast<int>(index)) {
                    timelineState.selTrack = index == 0 ? -1 : static_cast<int>(index) - 1;
                }
                if (rollTarget.track == static_cast<int>(index)) rollTarget = RollTarget{};
            }
        };

        if (trackMenuDevice) {
            const int pick = trackChoice - kDeviceBase;
            if (pick >= 0 && static_cast<std::size_t>(pick) < deviceMenuNames.size() && deviceMenuTrack < mixer.trackCount()) {
                MixerTrack& t = mixer.trackAt(deviceMenuTrack);
                const std::string& name = deviceMenuNames[static_cast<std::size_t>(pick)];
                if (!t.isRemoved() && !t.isMidi() && name != t.input.audioDevice) {
                    TrackInput after = t.input;
                    after.audioDevice = name;
                    undoStack.execute(std::make_unique<SetTrackInputCommand>(t, t.input, after, "Record Device"));
                }
            }
            trackChoice = -1;   // none of the track menu's business
        }
        if (trackMenuRoll) {
            if (trackChoice >= kRollPaste && trackChoice <= kRollDelete) rollAction = trackChoice;
            trackChoice = -1;   // none of the track menu's business
        }
        if (trackMenuRegion) {
            aura::ui::TimelineState& ts = timelineState;
            if (trackChoice == kAddLoop) ts.addLoopFromSelection();
            else if (trackChoice == kLoopToggle && ts.hasLoop) ts.loopOn = !ts.loopOn;
            else if (trackChoice == kRemoveLoop) ts.hasLoop = ts.loopOn = false;
            else if (trackChoice == kClearSel) ts.hasSel = false;
            else if (trackChoice == kRegionCollapseAll) setAllCollapsed(true);
            else if (trackChoice == kRegionExpandAll) setAllCollapsed(false);
            trackChoice = -1;   // none of the track menu's business
        }

        bool removeNow = false;
        if (haveSelTrack && trackChoice >= kColourBase &&
            trackChoice < kColourBase + static_cast<int>(aura::ui::kTrackColourCount)) {
            // A colour was picked.
            const auto colourNumber = static_cast<std::uint8_t>(trackChoice - kColourBase);
            MixerTrack& coloured = mixer.trackAt(static_cast<std::size_t>(timelineState.selTrack));
            if (coloured.colour != colourNumber) {
                undoStack.execute(std::make_unique<SetTrackColourCommand>(
                    coloured, coloured.colour, colourNumber));
            }
        } else if (trackMenuConfirm && trackChoice == kRemoveConfirm) {
            removeNow = true;   // "Cancel" (kRemoveCancel) does nothing
        } else if (!trackMenuConfirm && trackChoice == kRemove && haveSelTrack) {
            if (selTrackHasClips) {
                // Ask first, in the same menu, in the same place.
                trackMenuConfirm = true;
                trackMenuState.open = true;
                trackMenuState.atCursor = trackMenuWasAtCursor;
                fillConfirmItems();
                trackMenuItems = std::span<const aura::ui::PopupMenuItem>(menuItems.data(), menuCount);
            } else {
                removeNow = true;
            }
        } else if (!trackMenuConfirm && trackChoice == kCollapseAll) {
            setAllCollapsed(true);
        } else if (!trackMenuConfirm && trackChoice == kExpandAll) {
            setAllCollapsed(false);
        } else if (trackChoice == kRename && haveSelTrack) {
            timelineState.renameRequest = timelineState.selTrack;
            timelineState.renameInMixer = trackMenuFromMixer;   // the box goes where the menu came from
        } else if (trackChoice == kDuplicate &&
                   haveSelTrack && !trackMenuFull) {
            try {
                const auto source = static_cast<std::size_t>(timelineState.selTrack);
                undoStack.execute(std::make_unique<AddTrackCommand>(
                    mixer, engine,
                    [&mixer, &patternStore, source]() -> MixerTrack& {
                        MixerTrack& copy = mixer.duplicateTrack(source);
                        if (copy.isMidi()) {
                            // The copy gets its own notes (like Ctrl+D on a clip).
                            std::vector<MidiClipInstance> insts = copy.midi->instances();
                            patternStore.giveOwnPatterns(insts);
                            copy.midi->setInstances(std::move(insts));
                        }
                        return copy;
                    },
                    "Duplicate Track", trackListChanged));
            } catch (const std::exception& e) {
                std::cerr << "Could not duplicate track: " << e.what() << '\n';
                toastState.push(std::string("Could not duplicate the track: ") + e.what(), aura::ui::ToastLevel::Error);
            }
        } else if (!trackMenuFull &&
                   (trackChoice == kAddAudio || trackChoice == kAddMidi)) {
            try {
                const bool midi = (trackChoice == kAddMidi);
                std::string name = freeTrackName(midi ? "MIDI " : "Track ");
                undoStack.execute(std::make_unique<AddTrackCommand>(
                    mixer, engine,
                    [&mixer, midi, name = std::move(name)]() -> MixerTrack& {
                        return midi ? mixer.addMidiTrack(name) : mixer.addTrack(name);
                    },
                    midi ? "Add MIDI Track" : "Add Track", trackListChanged));
            } catch (const std::exception& e) {
                std::cerr << "Could not add track: " << e.what() << '\n';
                toastState.push(std::string("Could not add the track: ") + e.what(), aura::ui::ToastLevel::Error);
            }
        }

        // The "- Track" button: the same as "Remove track" in the menu (an empty track goes at once,
        // one with clips asks first, in a menu under the button).
        if (timelineState.removeRequest) {
            timelineState.removeRequest = false;
            if (haveSelTrack && !trackMenuState.open && !settingsState.open) {
                if (selTrackHasClips) {
                    const aura::ui::RectPx rb = aura::ui::TimelineWidget::removeButtonRect(layout.timeline);
                    trackMenuRegion = false;
                    trackMenuRoll = false;
                    trackMenuDevice = false;
                    trackMenuFromMixer = false;
                    openMainMenu(rb.x, rb.y + rb.h);
                    trackMenuConfirm = true;
                    fillConfirmItems();   // this frame is drawn with the question, not the main list
                    trackMenuItems = std::span<const aura::ui::PopupMenuItem>(menuItems.data(), menuCount);
                } else {
                    removeNow = true;
                }
            }
        }

        if (removeNow && haveSelTrack) {
            // Removing only flags the track. Its memory is freed when the audio thread is stopped,
            // so: flag it, stop the engine (that frees it and closes the gap), start it again.
            const std::size_t idx = static_cast<std::size_t>(timelineState.selTrack);
            pianoReleaseAll();
            mixer.removeTrack(idx);
            engine.stop();
            engine.start();

            // Track numbers after the removed one moved down by one. Drop everything that
            // pointed at the old numbering.
            const std::size_t left = mixer.trackCount();
            timelineState.selTrack = left == 0 ? -1 : static_cast<int>(std::min(idx, left - 1));
            clearTrackEditing();
            // The piano roll follows its track, or closes if that track is the one that went.
            if (rollTarget.track == static_cast<int>(idx)) rollTarget = RollTarget{};
            else if (rollTarget.track > static_cast<int>(idx)) --rollTarget.track;
            // Undo commands point at tracks that may be gone.
            undoStack.clear();
            ++projectGeneration;
        }
        if (!trackMenuState.open) {   // picked, cancelled or clicked away
            trackMenuConfirm = trackMenuRegion = trackMenuRoll = trackMenuDevice = false;
            trackMenuInOs = false;
            osPopup.close();
        }
        const bool menuBlocks = trackMenuWasOpen || trackMenuState.open ||
            (trackMenuHoldsMouse && (rawMouse.leftDown || rawMouse.leftReleased));
        trackMenuHoldsMouse = menuBlocks && rawMouse.leftDown;
        if (menuBlocks) {
            mouse = aura::ui::MouseInputState{};
            mouse.x = -10000.0f;
            mouse.y = -10000.0f;
        }

        // Floating panels sit on top of everything (the bottom one over the right one over the left
        // one): the mouse over one of them, or a drag that started on it, is that panel's. Everything
        // else then sees no pointer, but still gets the keys.
        const int viewW = window.drawableWidth();
        const int viewH = window.drawableHeight();
        using aura::ui::SidePanel;
        using BTab = aura::ui::BottomPanelState::Tab;
        aura::ui::RectPx tabFrame[aura::ui::BottomPanelState::kTabCount]{};   // floating bottom tabs
        for (int i = 0; i < aura::ui::BottomPanelState::kTabCount; ++i) {
            const BTab t = aura::ui::BottomPanelState::tabAt(i);
            if (panelState.isFloatingInApp(t)) tabFrame[i] = aura::ui::BottomPanel::floatingRect(panelState, t, viewW, viewH);
        }
        const aura::ui::RectPx rightFrame = rightPanelState.floating
            ? SidePanel::floatingRect(rightPanelState, SidePanel::Side::Right, viewW, viewH) : aura::ui::RectPx{};
        const aura::ui::RectPx leftFrame = leftPanelState.floating
            ? SidePanel::floatingRect(leftPanelState, SidePanel::Side::Left, viewW, viewH) : aura::ui::RectPx{};
        enum class FloatOwner { None, Left, Right, Bottom };
        FloatOwner floatOwner = FloatOwner::None;
        BTab ownerTab = BTab::Mixer;   // which bottom tab, when floatOwner is Bottom
        bool bottomOwns = false;
        for (int i = 0; i < aura::ui::BottomPanelState::kTabCount; ++i) {   // a drag in progress
            const BTab t = aura::ui::BottomPanelState::tabAt(i);
            if (panelState.isFloatingInApp(t) && panelState.floater(t).drag != aura::ui::BottomPanelState::FloatDrag::None) {
                bottomOwns = true;
                ownerTab = t;
            }
        }
        if (!bottomOwns && !(rightPanelState.floating && rightPanelState.floatDrag != aura::ui::SidePanelState::FloatDrag::None) &&
            !(leftPanelState.floating && leftPanelState.floatDrag != aura::ui::SidePanelState::FloatDrag::None)) {
            const BTab frontToBack[2] = {panelState.floatTop, panelState.backTab()};
            for (const BTab t : frontToBack) {   // the mouse over a floating tab: the one in front wins
                if (panelState.isFloatingInApp(t) &&
                    aura::ui::pointInRect(tabFrame[aura::ui::BottomPanelState::index(t)], mouse.x, mouse.y)) {
                    bottomOwns = true;
                    ownerTab = t;
                    break;
                }
            }
        }
        if (bottomOwns) {
            floatOwner = FloatOwner::Bottom;
        } else if (rightPanelState.floating && rightPanelState.floatDrag != aura::ui::SidePanelState::FloatDrag::None) {
            floatOwner = FloatOwner::Right;
        } else if (leftPanelState.floating && leftPanelState.floatDrag != aura::ui::SidePanelState::FloatDrag::None) {
            floatOwner = FloatOwner::Left;
        } else if (rightPanelState.floating && aura::ui::pointInRect(rightFrame, mouse.x, mouse.y)) {
            floatOwner = FloatOwner::Right;
        } else if (leftPanelState.floating && aura::ui::pointInRect(leftFrame, mouse.x, mouse.y)) {
            floatOwner = FloatOwner::Left;
        }
        aura::ui::MouseInputState floatMouse{};   // what the owning floating panel sees
        if (floatOwner != FloatOwner::None) {
            floatMouse = mouse;
            if (floatMouse.leftPressed) floatMouse.toggleLeftPressed = floatMouse.toggleBottomPressed = floatMouse.toggleRightPressed = false;
            mouse.x = mouse.y = -10000.0f;
            mouse.leftDown = mouse.leftPressed = mouse.leftReleased = mouse.leftDoubleClicked = false;
            mouse.rightPressed = false;
            mouse.wheelX = mouse.wheelY = 0.0f;
        }

        // The view buttons and F1 / F2 / F3 fold a docked panel; a floating one goes back to its side.
        auto toggleBottomPanel = [&]() noexcept {
            if (panelState.allFloating()) {
                panelState.dockAll();
            } else {
                panelState.collapsed = !panelState.collapsed;
            }
        };
        auto toggleSidePanel = [&](aura::ui::SidePanelState& st) noexcept {
            if (st.floating) {
                st.floating = false;
                st.collapsed = false;
            } else {
                st.collapsed = !st.collapsed;
            }
        };

        if (mouse.leftPressed) {
            const bool counting = rtAudioCtx.countInActive.load(std::memory_order_acquire);
            if (aura::ui::pointInRect(transportButtons.play, mouse.x, mouse.y)) {
                if (!counting) transport.play();   // (the count-in starts the song itself)
            } else if (aura::ui::pointInRect(transportButtons.pause, mouse.x, mouse.y)) {
                if (!counting) transport.pause();
            } else if (aura::ui::pointInRect(transportButtons.stop, mouse.x, mouse.y)) {
                rtAudioCtx.countInActive.store(false, std::memory_order_release);   // (stops a count-in too)
                transport.stop();
                if (counting) { finishRecording(); finishMidiRecording(); }
            } else if (aura::ui::pointInRect(transportButtons.record, mouse.x, mouse.y)) {
                if (anyAudioTake() || !mtakes.empty()) {
                    rtAudioCtx.countInActive.store(false, std::memory_order_release);
                    transport.stop();
                    finishRecording();
                    finishMidiRecording();
                }
                else startRecording();
            } else if (aura::ui::pointInRect(transportButtons.metronome, mouse.x, mouse.y)) {
                metronome.setEnabled(!metronome.isEnabled());
            } else if (aura::ui::pointInRect(transportButtons.pianoKeys, mouse.x, mouse.y)) {
                pianoKeysOn = !pianoKeysOn;
                if (!pianoKeysOn) pianoReleaseAll();
                else if (pianoMidiTrack(timelineState.selTrack) == nullptr) {
                    toastState.push("Piano keys on: select a MIDI track to play it.", aura::ui::ToastLevel::Info);
                }
            } else if (aura::ui::pointInRect(transportButtons.autoRec, mouse.x, mouse.y)) {
                timelineState.autoRecord = !timelineState.autoRecord;
            } else if (aura::ui::pointInRect(transportButtons.undo, mouse.x, mouse.y)) {
                timelineState.undoRequested = true;   // done below, with the keyboard's Ctrl+Z
            } else if (aura::ui::pointInRect(transportButtons.redo, mouse.x, mouse.y)) {
                timelineState.redoRequested = true;
            } else if (!leftAutoFolded && aura::ui::pointInRect(transportButtons.viewLeft, mouse.x, mouse.y)) {
                toggleSidePanel(leftPanelState);
            } else if (!bottomAutoFolded && aura::ui::pointInRect(transportButtons.viewBottom, mouse.x, mouse.y)) {
                toggleBottomPanel();
            } else if (!rightAutoFolded && aura::ui::pointInRect(transportButtons.viewRight, mouse.x, mouse.y)) {
                toggleSidePanel(rightPanelState);
            }
        }

        // F1 / F2 / F3 fold the left, bottom and right panels (same rules as the view buttons).
        if (mouse.toggleLeftPressed && !leftAutoFolded) toggleSidePanel(leftPanelState);
        if (mouse.toggleBottomPressed && !bottomAutoFolded) toggleBottomPanel();
        if (mouse.toggleRightPressed && !rightAutoFolded) toggleSidePanel(rightPanelState);

        // F4: the mixer in its own OS window, or back into the bottom panel. While it is out it counts
        // as a floating tab (gone from the strip; with no tab left the bottom panel goes away and the
        // timeline gets the height), but no in-app frame is drawn for it.
        const auto dockMixer = [&]() noexcept {
            const bool wasCollapsed = panelState.collapsed;
            detachedMixer.close();
            panelState.dock(BTab::Mixer);
            panelState.collapsed = wasCollapsed;   // dock() unfolds; leave the fold as the user had it
        };
        const auto dockRoll = [&]() noexcept {
            const bool wasCollapsed = panelState.collapsed;
            rollWindow.close();
            panelState.dock(BTab::PianoRoll);
            panelState.collapsed = wasCollapsed;
            rollState.drag = aura::ui::PianoRollState::Drag::None;
        };
        // Shift+F2 or the strip button: the shown bottom tab goes to its own OS window. With the mixer
        // shown, the mixer goes and the roll becomes the shown tab; a second press sends the roll out.
        // Closing a window docks its tab again.
        // A held key sends a stream of presses (the window that opens takes the focus, which also
        // restarts the repeat), so ignore presses that come right after one.
        static std::uint64_t lastMixerToggleMs = 0;
        const std::uint64_t toggleNowMs = SDL_GetTicks64();
        const bool popOutAllowed = toggleNowMs - lastMixerToggleMs >= 400;
        // Which tab goes out: the one whose floating title bar button was clicked, or the docked tab
        // the key / strip button asked for.
        int outTab = -1;
        if (panelState.windowTab >= 0) {
            outTab = panelState.windowTab;
        } else if ((mouse.windowBottomPressed || panelState.windowRequested) && !panelState.allFloating() &&
                   aura::ui::BottomPanelState::canFloat(panelState.tab)) {   // (the FX tab has no window)
            outTab = aura::ui::BottomPanelState::index(panelState.tab);
        }
        panelState.windowTab = -1;
        panelState.windowRequested = false;
        if (outTab >= 0 && popOutAllowed && timelineState.renameTrack < 0) {
            lastMixerToggleMs = toggleNowMs;
            const BTab t = aura::ui::BottomPanelState::tabAt(outTab);
            if (!panelState.floater(t).osWindow) {
                if (t == BTab::Mixer) {
                    if (!openMixerWindow()) {
                        std::cerr << "Could not open the mixer window\n";
                        toastState.push("Could not open the mixer window.", aura::ui::ToastLevel::Warning);
                    }
                } else {
                    if (!openRollWindow()) {
                        std::cerr << "Could not open the piano roll window\n";
                        toastState.push("Could not open the piano roll window.", aura::ui::ToastLevel::Warning);
                    }
                    else rollFocusPending = true;   // the window's size is not the panel's: scroll to the notes again
                }
            }
        }
        // Closing the mixer window with its own close button puts the mixer back.
        if (detachedMixer.isOpen() && detachedMixer.closeRequested()) dockMixer();
        if (rollWindow.isOpen() && rollWindow.closeRequested()) dockRoll();

        // Renaming a track: the text box owns the keyboard, so shortcuts (Delete, S, Ctrl+Z ...) are
        // switched off while it is open.
        if (timelineState.renameTrack >= 0 || browserState.editCard >= 0 ||
            inspectorState.editField != aura::ui::InspectorState::None) {
            mouse.deletePressed = mouse.splitPressed = mouse.duplicatePressed = false;
            mouse.copyPressed = mouse.cutPressed = mouse.pastePressed = false;
            mouse.selectAllPressed = mouse.deselectPressed = false;
            mouse.undoPressed = mouse.redoPressed = mouse.savePressed = false;
            mouse.toggleLeftPressed = mouse.toggleBottomPressed = mouse.toggleRightPressed = false;
        } else if (timelineState.autoPickTrack >= 0) {   // the "+ lane" search row: the same, but Esc still closes the list
            mouse.deletePressed = mouse.splitPressed = mouse.duplicatePressed = false;
            mouse.copyPressed = mouse.cutPressed = mouse.pastePressed = false;
            mouse.selectAllPressed = false;
            mouse.undoPressed = mouse.redoPressed = mouse.savePressed = false;
            mouse.toggleLeftPressed = mouse.toggleBottomPressed = mouse.toggleRightPressed = false;
        }

        // The mixer window has no editing keys, but they must not reach the main window either: its
        // last pointer position can still be over a clip (Delete would remove it).
        const aura::ui::MouseInputState rollKeys = mouse;
        if ((rollWindow.isOpen() && rollWindow.hasKeyboardFocus()) || detachedMixer.hasKeyboardFocus()) {
            mouse.deletePressed = mouse.splitPressed = mouse.duplicatePressed = false;
            mouse.duplicateSharedPressed = mouse.makeUniquePressed = false;
            mouse.copyPressed = mouse.cutPressed = mouse.pastePressed = false;
            mouse.selectAllPressed = mouse.deselectPressed = false;
        }

        // Inspector (right panel): shows the selected track and clip. Its buttons for a clip act through
        // the same code as the keys (Ctrl+D, U), so they are handed to the timeline below.
        bool inspectorDuplicate = false;
        bool inspectorUnique = false;
        {
            using aura::ui::RectPx;
            namespace ui = aura::ui;
            RectPx body{};
            if (rightPanelState.floating) {
                body = SidePanel::floatingBodyRect(SidePanel::floatingRect(rightPanelState, SidePanel::Side::Right, viewW, viewH));
            } else if (layout.rightPanelVisible && !layout.rightCollapsed) {
                body = SidePanel::contentRect(layout.rightPanel, false);
            }
            const ui::MouseInputState& im =
                (rightPanelState.floating && floatOwner == FloatOwner::Right) ? floatMouse : mouse;

            ui::InspectorView& iv = inspectorState.view;
            iv = ui::InspectorView{};
            // Is the bottom panel's FX tab on screen (docked, not folded)? Then it holds the effect sliders.
            const bool fxTabShown = layout.mixerVisible && !layout.collapsed && !panelState.collapsed &&
                                    !panelState.allFloating() && panelState.tab == aura::ui::BottomPanelState::Tab::Fx;
            const ui::RectPx fxTabContent = fxTabShown ? aura::ui::BottomPanel::contentRect(layout.mixer, false) : ui::RectPx{};
            const int st = timelineState.selTrack;
            if (st >= 0 && static_cast<std::size_t>(st) < mixer.trackCount() &&
                !mixer.trackAt(static_cast<std::size_t>(st)).isRemoved()) {
                const MixerTrack& t = mixer.trackAt(static_cast<std::size_t>(st));
                iv.hasTrack = true;
                iv.track = st;
                iv.trackName = t.track->name();
                iv.colour = t.colour;
                iv.midi = t.isMidi();
                iv.audioInput = t.input.audio;
                iv.midiSource = midiSourceText(t.input.midiSource);
                iv.audioDevice = audioDeviceText(t.input.audioDevice);
                iv.monitor = t.input.monitor;
                iv.offsetText = t.input.recordOffsetMs >= 0 ? "Offset: " + std::to_string(t.input.recordOffsetMs) + " ms"
                                                            : "Offset: auto (" + std::to_string(defaultOffsetMs()) + " ms)";
                iv.midiChannel = t.input.midiChannel;
                if (t.isMidi()) {
                    const SynthSettings ss = t.midi->synthSettings();
                    iv.synthWave = static_cast<int>(ss.wave);
                    iv.synth = {ss.attack, ss.decay, ss.sustain, ss.release};
                }
                iv.gain = t.getGain();
                iv.pan = t.getPan();
                iv.mute = t.isMuted();
                iv.solo = t.isSolo();
                iv.sendSlots = static_cast<int>(std::min(t.sendSlots, kMaxSendsPerTrack));
                iv.buses = static_cast<int>(mixer.returnBusCount());
                for (std::size_t b = 0; b < mixer.returnBusCount() && b < 16; ++b) {
                    std::snprintf(iv.busName[b], sizeof iv.busName[b], "%s", mixer.busName(b).c_str());
                }
                for (std::size_t k = 0; k < iv.sends.size(); ++k) {
                    const SendSettings cur = SendSettings::of(t.sendAt(k));
                    iv.sends[k] = {cur.enabled, static_cast<int>(cur.bus), cur.level, cur.preFader};
                }
                const int sc = timelineState.selClip;
                if (t.isMidi()) {
                    const std::vector<MidiClipInstance>& inst = t.midi->instances();
                    iv.clipCount = static_cast<int>(inst.size());
                    if (sc >= 0 && static_cast<std::size_t>(sc) < inst.size() &&
                        patternStore.valid(inst[static_cast<std::size_t>(sc)].patternId)) {
                        const std::uint32_t pid = inst[static_cast<std::size_t>(sc)].patternId;
                        iv.hasClip = true;
                        iv.clip = sc;
                        iv.clipMidi = true;
                        iv.clipName = patternStore.name(pid);
                        iv.clipTranspose = inst[static_cast<std::size_t>(sc)].transpose;
                        for (std::size_t i = 0; i < mixer.trackCount(); ++i) {
                            const MixerTrack& o = mixer.trackAt(i);
                            if (o.isRemoved() || !o.isMidi()) continue;
                            for (const MidiClipInstance& c : o.midi->instances()) {
                                if (c.patternId == pid) ++iv.uses;
                            }
                        }
                        const int bars = aura::ui::BrowserWidget::patternBars(
                            patternStore.pattern(pid), std::max(1.0, static_cast<double>(transport.beatsPerBar())));
                        iv.clipInfo = std::to_string(bars) + (bars == 1 ? " bar - used x" : " bars - used x") +
                                      std::to_string(iv.uses);
                    }
                } else {
                    const std::vector<AudioClip>& clips = t.track->clips();
                    iv.clipCount = static_cast<int>(clips.size());
                    if (sc >= 0 && static_cast<std::size_t>(sc) < clips.size() &&
                        clips[static_cast<std::size_t>(sc)].data != nullptr) {
                        const AudioClip& c = clips[static_cast<std::size_t>(sc)];
                        const double sr = std::max(1.0, static_cast<double>(engine.sampleRate()));
                        iv.hasClip = true;
                        iv.clip = sc;
                        iv.clipMidi = false;
                        iv.clipName = c.data->name();
                        iv.clipInfo = "audio clip";
                        iv.clipGain = c.safeGain();
                        iv.seconds = {static_cast<double>(c.timelineStartFrame) / sr,
                                      static_cast<double>(c.lengthFrames) / sr,
                                      static_cast<double>(c.fadeInFrames) / sr,
                                      static_cast<double>(c.fadeOutFrames) / sr};
                    }
                }
            }

            if (clapScanner.generation() != clapSeenGeneration) {
                clapSeenGeneration = clapScanner.generation();
                clapPlugins = clapScanner.results();
                clapLabels.clear();
                browserState.plugins.clear();
                for (const ClapPluginEntry& p : clapPlugins) {
                    clapLabels.push_back(p.vendor.empty() ? p.name : p.name + "  (" + p.vendor + ")");
                    browserState.plugins.push_back({p.name, p.vendor});
                }
            }
            browserState.pluginsScanning = clapScanner.running();
            if (browserState.rescanReady) {
                browserState.rescanReady = false;
                clapScanner.start(settings.clapFolders);
            }
            iv.fxPlugins = &clapLabels;
            iv.fxBottomShown = fxTabShown && fxTabContent.w > 0.0f && fxTabContent.h > 0.0f;

            // The FX tab shows the chain of the selected track (target -1) or of a return bus.
            iv.buses = static_cast<int>(mixer.returnBusCount());
            if (inspectorState.fxTarget >= iv.buses) inspectorState.fxTarget = -1;   // that bus is gone (a smaller project was opened)
            const auto fxChainNow = [&]() -> FxChain* {
                const int tgt = inspectorState.fxTarget;
                if (tgt >= 0) return &mixer.returnBusAt(static_cast<std::size_t>(tgt)).fx;
                if (iv.hasTrack) return &mixer.trackAt(static_cast<std::size_t>(iv.track)).fx;
                return nullptr;
            };
            const auto fxRigNow = [&]() -> AutomationRig* {   // the lanes of the same track or bus
                const int tgt = inspectorState.fxTarget;
                if (tgt >= 0) return &mixer.returnBusAt(static_cast<std::size_t>(tgt)).automation;
                if (iv.hasTrack) return &mixer.trackAt(static_cast<std::size_t>(iv.track)).automation;
                return nullptr;
            };
            static_assert(ui::InspectorView::kFxSlots == kMaxFxSlots);
            iv.fxTarget = inspectorState.fxTarget;
            if (const FxChain* chain = fxChainNow()) {
                iv.fxAvailable = true;
                iv.fxCount = static_cast<int>(chain->count());
                iv.fxChainLatency = chain->latencySamples();
                iv.fxSampleRate = static_cast<double>(engine.sampleRate());
                if (iv.fxTarget >= 0) {
                    std::snprintf(iv.fxTargetName, sizeof iv.fxTargetName, "%s", mixer.busName(static_cast<std::size_t>(iv.fxTarget)).c_str());
                } else {
                    std::snprintf(iv.fxTargetName, sizeof iv.fxTargetName, "Track: %s", iv.trackName.c_str());
                }
                for (std::size_t i = 0; i < kMaxFxSlots; ++i) {
                    const AudioEffect* e = chain->at(i);
                    if (e == nullptr) continue;
                    ui::InspectorView::FxSlot& fs = iv.fx[i];
                    fs.used = true;
                    fs.bypassed = e->isBypassed();
                    if (const auto* ce = dynamic_cast<const ClapEffect*>(e)) {
                        fs.hasGui = ce->hasGui();
                        fs.guiOpen = ce->guiOpen();
                    }
                    fs.latency = e->latencySamples();
                    fs.hasSidechain = e->hasSidechainInput();
                    if (fs.hasSidechain) {
                        const int src = e->sidechainSource();
                        const bool ok = src >= 0 && static_cast<std::size_t>(src) < mixer.trackCount() &&
                                        !mixer.trackAt(static_cast<std::size_t>(src)).isRemoved();
                        std::snprintf(fs.sidechainName, sizeof fs.sidechainName, "%s",
                                      ok ? mixer.trackAt(static_cast<std::size_t>(src)).track->name().c_str() : "none");
                    }
                    std::snprintf(fs.name, sizeof fs.name, "%s", e->typeName());
                    fs.paramCount = static_cast<int>(std::min<std::size_t>(e->paramCount(), fs.params.size()));
                    for (int p = 0; p < fs.paramCount; ++p) {
                        const auto pi = static_cast<std::size_t>(p);
                        const EffectParamInfo info = e->paramInfo(pi);
                        ui::InspectorView::FxParam& fp = fs.params[pi];
                        std::snprintf(fp.name, sizeof fp.name, "%s", info.name);
                        fp.value = e->param(pi);
                        fp.norm = effectParamToNorm(info, fp.value);
                        fp.choice = info.kind == EffectParamInfo::Kind::Choice;
                        if (const AutomationRig* rig = fxRigNow()) {
                            fp.handed = rig->handOverrides([&](const AutomationRig::Entry& en) {
                                return en.target.kind == AutomationTarget::Kind::EffectParam && en.target.index == static_cast<int>(i) &&
                                       en.target.effectType == e->typeKey() && en.target.paramName == info.name && !en.lane.empty();
                            });
                            for (const AutomationRig::Entry& en : rig->entries()) {
                                if (en.target.kind == AutomationTarget::Kind::EffectParam && en.target.index == static_cast<int>(i) &&
                                    en.target.effectType == e->typeKey() && en.target.paramName == info.name && !en.lane.empty()) {
                                    fp.driven = true;
                                }
                            }
                        }
                        formatEffectParam(info, fp.value, fp.text, sizeof fp.text);
                    }
                }
            } else {
                std::snprintf(iv.fxTargetName, sizeof iv.fxTargetName, "No track selected");
            }

            ui::InspectorWidget::update(inspectorState, im, rawMouse, dtSec, body);
            // The sliders of the bottom FX tab report through the same flags, handled right below.
            if (iv.fxBottomShown) {
                ui::FxPanelWidget::update(inspectorState, mouse, fxTabContent);
            } else {
                inspectorState.fxpDrag = false;
            }

            // The name and number boxes need typed characters.
            const bool wantTyping = inspectorState.editField != ui::InspectorState::None;
            if (wantTyping != inspectorTyping) {
                inspectorTyping = wantTyping;
                if (inspectorTyping || (timelineState.renameTrack < 0 && browserState.editCard < 0)) {
                    window.setTextInput(inspectorTyping);
                }
            }

            ui::InspectorState& is = inspectorState;
            if (FxChain* chain = fxChainNow()) {
                const auto slot = static_cast<std::size_t>(std::clamp(is.fxSlot, 0, static_cast<int>(kMaxFxSlots) - 1));
                const auto par = static_cast<std::size_t>(std::clamp(is.fxParam, 0, 3));
                AudioEffect* e = chain->at(slot);
                const bool paramOk = e != nullptr && par < e->paramCount();
                if (is.fxParamReady && paramOk) {   // a slider is being dragged: follow it, no undo step yet
                    e->setParam(par, effectParamFromNorm(e->paramInfo(par), is.newFxNorm));
                }
                if (is.fxCommitReady && paramOk) {
                    undoStack.execute(std::make_unique<FxSettingCommand>(*chain, slot, par, is.fxCommitFrom, is.fxCommitTo));
                }
                if (is.fxChoiceReady && paramOk) {
                    const EffectParamInfo info = e->paramInfo(par);
                    const float cur = e->param(par);
                    const int n = std::max(info.choiceCount, 1);
                    const float next = static_cast<float>((static_cast<int>(std::lround(cur)) + 1) % n);
                    undoStack.execute(std::make_unique<FxSettingCommand>(*chain, slot, par, cur, next));
                }
                if (is.fxResetReady && paramOk) {
                    const float cur = e->param(par);
                    const float def = e->paramInfo(par).defaultValue;
                    if (cur != def) undoStack.execute(std::make_unique<FxSettingCommand>(*chain, slot, par, cur, def));
                }
                if (is.fxBypassReady && e != nullptr) {
                    undoStack.execute(std::make_unique<FxSettingCommand>(
                        *chain, slot, FxSettingCommand::kBypass, e->isBypassed() ? 1.0f : 0.0f, e->isBypassed() ? 0.0f : 1.0f));
                }
                if (is.fxRemoveReady && e != nullptr) {
                    undoStack.execute(std::make_unique<FxSlotCommand>(*chain, slot, FxSlotCommand::Mode::Remove, nullptr, fxRigNow()));
                }
                if (is.fxMoveReady && e != nullptr && (is.fxMoveDir == -1 || is.fxMoveDir == 1)) {   // swap with the next effect up / down
                    std::size_t other = slot;
                    if (is.fxMoveDir < 0) {
                        for (std::size_t j = slot; j-- > 0;) if (chain->at(j) != nullptr) { other = j; break; }
                    } else {
                        for (std::size_t j = slot + 1; j < kMaxFxSlots; ++j) if (chain->at(j) != nullptr) { other = j; break; }
                    }
                    if (other != slot) undoStack.execute(std::make_unique<FxMoveCommand>(*chain, slot, other, fxRigNow()));
                }
                if (is.fxSidechainReady && e != nullptr && e->hasSidechainInput()) {
                    // The next track in line (none, track 1, 2 ...), skipping removed tracks and the ones that would make a loop.
                    const int dest = (is.fxTarget < 0 && iv.hasTrack) ? iv.track : -1;
                    const int count = static_cast<int>(mixer.trackCount());
                    const int cur = e->sidechainSource();
                    int next = -1;
                    for (int step = 1; step <= count + 1; ++step) {
                        const int cand = ((cur + 1 + step) % (count + 1)) - 1;   // -1, 0 .. count-1, cyclic, after `cur`
                        if (cand < 0) { next = -1; break; }
                        const auto ci = static_cast<std::size_t>(cand);
                        if (mixer.trackAt(ci).isRemoved()) continue;
                        if (dest >= 0 && mixer.sidechainWouldLoop(static_cast<std::size_t>(dest), ci)) continue;
                        next = cand;
                        break;
                    }
                    if (next != cur) {
                        undoStack.execute(std::make_unique<FxSettingCommand>(
                            *chain, slot, FxSettingCommand::kSidechain, static_cast<float>(cur), static_cast<float>(next)));
                    }
                }
                if (is.fxOpenReady) {   // a plugin's own window (not an undo step: it changes nothing in the project by itself)
                    if (auto* ce = dynamic_cast<ClapEffect*>(e)) {
                        std::string why;
                        if (ce->guiOpen()) ce->closeGui();
                        else if (!ce->openGui(why)) toastState.push(why, aura::ui::ToastLevel::Error);
                    }
                }
                if (is.fxPickReady && is.fxPickIndex >= 0 && static_cast<std::size_t>(is.fxPickIndex) < clapPlugins.size()) {
                    const ClapPluginEntry& entry = clapPlugins[static_cast<std::size_t>(is.fxPickIndex)];
                    const std::size_t free = chain->firstFree();
                    if (free < kMaxFxSlots) {
                        auto plugin = std::make_unique<ClapEffect>(entry.path, entry.id, entry.name);
                        if (plugin->isMissing()) {
                            toastState.push("Could not load " + entry.name + ": " + plugin->loadError(), aura::ui::ToastLevel::Error);
                        } else {
                            undoStack.execute(std::make_unique<FxSlotCommand>(*chain, free, FxSlotCommand::Mode::Add, std::move(plugin)));
                        }
                    }
                }
                if (is.fxAddReady) {
                    const std::size_t free = chain->firstFree();
                    if (free < kMaxFxSlots && is.fxAddType >= 0 && is.fxAddType < static_cast<int>(kFxTypeCount)) {
                        undoStack.execute(std::make_unique<FxSlotCommand>(
                            *chain, free, FxSlotCommand::Mode::Add, makeEffect(static_cast<FxType>(is.fxAddType))));
                    }
                }
            }
            if (is.fxSelectReady) {   // an effect's name was clicked: show it in the bottom FX tab (a folded panel stays folded)
                is.fxSelectReady = false;
                if (layout.mixerVisible && !layout.collapsed && !panelState.collapsed && !panelState.allFloating()) {
                    panelState.tab = aura::ui::BottomPanelState::Tab::Fx;
                }
            }
            is.fxParamReady = is.fxCommitReady = is.fxChoiceReady = is.fxResetReady = false;
            is.fxBypassReady = is.fxRemoveReady = is.fxAddReady = is.fxPickReady = is.fxOpenReady = is.fxMoveReady = is.fxSidechainReady = false;
            if (iv.hasTrack) {
                MixerTrack& t = mixer.trackAt(static_cast<std::size_t>(iv.track));
                if (is.gainReady) t.setGain(is.newGain);
                if (is.panReady) t.setPan(is.newPan);
                // M and S are undo steps; a finished slider drag or a reset is one step too (the value is already set).
                if (is.muteReady) {
                    undoStack.execute(std::make_unique<SetTrackMixCommand>(
                        t, SetTrackMixCommand::Kind::Mute, t.isMuted() ? 1.0f : 0.0f, t.isMuted() ? 0.0f : 1.0f));
                }
                if (is.soloReady) {
                    undoStack.execute(std::make_unique<SetTrackMixCommand>(
                        t, SetTrackMixCommand::Kind::Solo, t.isSolo() ? 1.0f : 0.0f, t.isSolo() ? 0.0f : 1.0f));
                }
                {   // where a take on this track comes from: every change is one undo step
                    TrackInput after = t.input;
                    const char* what = nullptr;
                    if (!t.isMidi() && is.audioInputReady) {
                        after.audio = std::clamp(is.newAudioInput, 0, 2);
                        what = "Record Input";
                    }
                    if (!t.isMidi() && is.audioDeviceReady) {   // the list of inputs opens at the mouse (next frame)
                        deviceMenuRequest = true;
                        deviceMenuTrack = static_cast<std::size_t>(iv.track);
                        deviceMenuX = mouse.x;
                        deviceMenuY = mouse.y;
                    }
                    if (!t.isMidi() && is.monitorReady) {
                        after.monitor = !t.input.monitor;
                        what = "Record Monitor";
                    }
                    if (!t.isMidi() && is.offsetReady) {   // from what the track uses now (auto: the app's value)
                        after.recordOffsetMs = is.offsetAuto ? -1 : std::clamp((t.input.recordOffsetMs >= 0 ? t.input.recordOffsetMs : defaultOffsetMs()) + is.offsetDelta, 0, 500);
                        what = "Record Offset";
                    }
                    if (t.isMidi() && is.midiSourceReady) {   // the next source
                        const std::vector<std::string> list = midiSourceChoices(t.input.midiSource);
                        const auto it = std::find(list.begin(), list.end(), t.input.midiSource);
                        const std::size_t next = (static_cast<std::size_t>(it - list.begin()) + 1) % list.size();
                        after.midiSource = list[next];
                        what = "MIDI Input";
                    }
                    if (t.isMidi() && is.midiChannelReady) {
                        after.midiChannel = std::clamp(t.input.midiChannel + is.midiChannelDelta, 0, 16);
                        what = "MIDI Channel";
                    }
                    if (what != nullptr && after != t.input) {
                        undoStack.execute(std::make_unique<SetTrackInputCommand>(t, t.input, after, what));
                    }
                }
                if (t.isMidi()) {   // the track's synth: sliders follow the drag, a finished drag / reset / button is one undo step
                    const auto setField = [](SynthSettings& s, int idx, float v) {
                        (idx == 0 ? s.attack : idx == 1 ? s.decay : idx == 2 ? s.sustain : s.release) = v;
                    };
                    if (is.synthAdsrReady && is.synthIdx >= 0 && is.synthIdx < 4) {
                        SynthSettings now = t.midi->synthSettings();
                        setField(now, is.synthIdx, is.newSynthValue);
                        t.midi->setSynthSettings(now);
                    }
                    if (is.commitReady && is.commitKind >= 5 && is.commitKind <= 8) {
                        const SynthSettings after = t.midi->synthSettings();
                        SynthSettings before = after;
                        setField(before, is.commitKind - 5, is.commitFrom);
                        undoStack.execute(std::make_unique<SetSynthCommand>(*t.midi, before, after, "Synth Envelope"));
                    }
                    if (is.synthWaveReady) {
                        const SynthSettings before = t.midi->synthSettings();
                        SynthSettings after = before;
                        after.wave = static_cast<SynthWaveform>(std::clamp(is.newSynthWave, 0, 3));
                        undoStack.execute(std::make_unique<SetSynthCommand>(*t.midi, before, after, "Synth Waveform"));
                    }
                }
                if (is.commitReady && (is.commitKind == 1 || is.commitKind == 2)) {
                    undoStack.execute(std::make_unique<SetTrackMixCommand>(
                        t, is.commitKind == 1 ? SetTrackMixCommand::Kind::Volume : SetTrackMixCommand::Kind::Pan,
                        is.commitFrom, is.commitTo));
                }
                // Sends: the level follows the drag; a finished drag, a reset and every button is one undo step.
                if (is.sendLevelReady && is.sendIdx >= 0 && static_cast<std::size_t>(is.sendIdx) < kMaxSendsPerTrack) {
                    t.sendAt(static_cast<std::size_t>(is.sendIdx)).level.store(is.newSendLevel, std::memory_order_release);
                }
                if (is.commitReady && is.commitKind == 3 && is.commitSend >= 0 &&
                    static_cast<std::size_t>(is.commitSend) < kMaxSendsPerTrack) {
                    const auto slot = static_cast<std::size_t>(is.commitSend);
                    SendSettings before = SendSettings::of(t.sendAt(slot));
                    SendSettings after = before;
                    before.level = is.commitFrom;
                    after.level = is.commitTo;
                    undoStack.execute(std::make_unique<SetSendCommand>(t, slot, before, after));
                }
                if (is.addSendReady && t.sendSlots < kMaxSendsPerTrack) {
                    undoStack.execute(std::make_unique<SetSendSlotCountCommand>(t, t.sendSlots, t.sendSlots + 1));
                }
                if (is.addBusReady && mixer.returnBusCount() < kMaxReturnBuses) {
                    undoStack.execute(std::make_unique<SetReturnBusCountCommand>(mixer, mixer.returnBusCount(),
                                                                                  mixer.returnBusCount() + 1));
                }
                if (is.sendEditReady && is.sendEditIdx >= 0 && static_cast<std::size_t>(is.sendEditIdx) < kMaxSendsPerTrack) {
                    const auto slot = static_cast<std::size_t>(is.sendEditIdx);
                    const SendSettings before = SendSettings::of(t.sendAt(slot));
                    SendSettings after = before;
                    if (is.sendEditKind == 0) after.enabled = !before.enabled;
                    else if (is.sendEditKind == 1) after.bus = (before.bus + 1) % std::max<std::size_t>(1, mixer.returnBusCount());
                    else after.preFader = !before.preFader;
                    undoStack.execute(std::make_unique<SetSendCommand>(t, slot, before, after));
                }
                if (is.renameReady && is.renameText != t.track->name()) {
                    undoStack.execute(std::make_unique<RenameTrackCommand>(*t.track, t.track->name(), is.renameText));
                }
                if (is.colourReady && is.newColour != t.colour && is.newColour < aura::ui::kTrackColourCount) {
                    undoStack.execute(std::make_unique<SetTrackColourCommand>(t, t.colour, is.newColour));
                }
                // Clip gain: the slider sets it live, a finished drag or a reset is one undo step.
                if ((is.clipGainReady || (is.commitReady && is.commitKind == 4)) && !t.isMidi() && iv.hasClip && !iv.clipMidi &&
                    static_cast<std::size_t>(iv.clip) < t.track->clips().size()) {
                    std::vector<AudioClip> now = t.track->clips();
                    const auto ci = static_cast<std::size_t>(iv.clip);
                    if (is.clipGainReady) {
                        now[ci].gain = std::clamp(is.newClipGain, 0.0f, AudioClip::kMaxGain);
                        t.track->setClips(now);
                    }
                    if (is.commitReady && is.commitKind == 4) {
                        std::vector<AudioClip> before = now;
                        before[ci].gain = is.commitFrom;
                        undoStack.execute(std::make_unique<SetTrackClipsCommand>(*t.track, std::move(before), std::move(now), "Clip Gain"));
                    }
                }
                // MIDI clip transpose: [-] / [+] / double-click to reset. One undo step per click; the clip
                // (not its pattern) is changed, so clips that share a pattern can be transposed apart.
                if (is.transposeReady && t.isMidi() && iv.hasClip && iv.clipMidi &&
                    static_cast<std::size_t>(iv.clip) < t.midi->instances().size()) {
                    std::vector<MidiClipInstance> before = t.midi->instances();
                    std::vector<MidiClipInstance> after = before;
                    MidiClipInstance& c = after[static_cast<std::size_t>(iv.clip)];
                    c.transpose = is.transposeReset ? 0
                        : std::clamp(c.transpose + is.transposeDelta, -kMaxTranspose, kMaxTranspose);
                    if (c.transpose != before[static_cast<std::size_t>(iv.clip)].transpose) {
                        undoStack.execute(std::make_unique<SetMidiInstancesCommand>(
                            *t.midi, std::move(before), std::move(after), "Transpose Clip"));
                    }
                }
                if (is.fieldReady && !t.isMidi() && iv.hasClip && !iv.clipMidi) {
                    // A typed number: start, length, fade in or fade out, in seconds. Each edit is one undo step.
                    const double sr = std::max(1.0, static_cast<double>(engine.sampleRate()));
                    const std::size_t maxFrame = static_cast<std::size_t>(
                        transport.beatsToFrames(static_cast<double>(aura::ui::TimelineWidget::kBeats), sr));
                    const std::size_t frames = static_cast<std::size_t>(std::llround(std::min(is.fieldSeconds, 1.0e7) * sr));
                    std::vector<AudioClip> before = t.track->clips();
                    std::vector<AudioClip> after = before;
                    AudioClip& c = after[static_cast<std::size_t>(iv.clip)];
                    switch (is.fieldIndex) {
                        case ui::InspectorState::Start:
                            c.timelineStartFrame = std::min(frames, maxFrame > c.lengthFrames ? maxFrame - c.lengthFrames : 0);
                            break;
                        case ui::InspectorState::Length:
                            if (frames > 0) (void)c.trimEndTo(std::min(c.timelineStartFrame + frames, maxFrame));
                            break;
                        case ui::InspectorState::FadeIn:
                            c.fadeInFrames = std::min(frames, c.lengthFrames - std::min(c.fadeOutFrames, c.lengthFrames));
                            break;
                        case ui::InspectorState::FadeOut:
                            c.fadeOutFrames = std::min(frames, c.lengthFrames - std::min(c.fadeInFrames, c.lengthFrames));
                            break;
                        default: break;
                    }
                    const AudioClip& o = before[static_cast<std::size_t>(iv.clip)];
                    if (c.timelineStartFrame != o.timelineStartFrame || c.lengthFrames != o.lengthFrames ||
                        c.fadeInFrames != o.fadeInFrames || c.fadeOutFrames != o.fadeOutFrames) {
                        undoStack.execute(std::make_unique<SetTrackClipsCommand>(
                            *t.track, std::move(before), std::move(after), "Edit Clip"));
                    }
                }
                inspectorUnique = is.uniqueReady;
                inspectorDuplicate = is.duplicateReady;
            }
            is.gainReady = is.panReady = is.muteReady = is.soloReady = is.commitReady = false;
            is.synthWaveReady = is.synthAdsrReady = false;
            is.audioInputReady = is.audioDeviceReady = is.midiSourceReady = is.midiChannelReady = false;
            is.monitorReady = is.offsetReady = is.offsetAuto = false;
            is.sendLevelReady = is.sendEditReady = is.addSendReady = is.addBusReady = is.clipGainReady = false;
            is.renameReady = is.colourReady = is.fieldReady = false;
            is.uniqueReady = is.duplicateReady = false;
            is.transposeReady = is.transposeReset = false;
            is.transposeDelta = 0;
        }

        // Clip editing keys go to whatever is under the mouse: the timeline, or the piano roll.
        // Undo / redo are global.
        const bool overTimeline = aura::ui::pointInRect(layout.timeline, mouse.x, mouse.y);
        aura::ui::MouseInputState timelineMouse = mouse;
        if (!overTimeline) {
            timelineMouse.deletePressed = false;
            timelineMouse.splitPressed = false;
            timelineMouse.duplicatePressed = false;
            timelineMouse.duplicateSharedPressed = false;
            timelineMouse.makeUniquePressed = false;
        } else {
            mouse.deletePressed = false;   // not for the piano roll
        }
        if (inspectorDuplicate) timelineMouse.duplicatePressed = true;   // the inspector's buttons
        if (inspectorUnique) timelineMouse.makeUniquePressed = true;

        // No undo / redo while a note is being dragged: finish the gesture first.
        if (rollState.drag != aura::ui::PianoRollState::Drag::None) {
            timelineMouse.undoPressed = false;
            timelineMouse.redoPressed = false;
        }
        const std::size_t undoCountBefore = undoStack.undoCount();
        const std::size_t redoCountBefore = undoStack.redoCount();

        // Ruler scrubbing, scrollbars, mouse wheel, clip select / move / trim / split / delete
        aura::ui::TimelineWidget::update(
            timelineState, timelineMouse, dtSec, layout.timeline, transport,
            engine.sampleRate(), mixer.trackCount(), &mixer, &undoStack, &patternStore
        );

        // Ctrl+Z / Ctrl+Shift+Z, asked for by the timeline. Done here, not inside update(), because
        // an undo can add or take out a whole track.
        // The selected clip stays selected when it is still there (same track, same place in the list);
        // otherwise nothing is selected. (It can be a neighbour after an undo that adds or takes out clips.)
        const auto dropSelClipIfGone = [&]() {
            const int st = timelineState.selTrack;
            const int sc = timelineState.selClip;
            bool ok = st >= 0 && sc >= 0 && static_cast<std::size_t>(st) < mixer.trackCount();
            if (ok) {
                const MixerTrack& t = mixer.trackAt(static_cast<std::size_t>(st));
                const std::size_t n = t.isRemoved() ? 0 : (t.isMidi() ? t.midi->instances().size() : t.track->clips().size());
                ok = static_cast<std::size_t>(sc) < n;
            }
            if (!ok) timelineState.selClip = -1;
        };
        if (timelineState.undoRequested) {
            if (undoStack.undo()) dropSelClipIfGone();
            timelineState.undoRequested = false;
        }
        if (timelineState.redoRequested) {
            if (undoStack.redo()) dropSelClipIfGone();
            timelineState.redoRequested = false;
        }

        // "Make Unique" on the clip the piano roll shows: keep showing that clip, now on its own notes.
        if (timelineState.madeUniqueTrack >= 0) {
            if (rollTarget.open && rollTarget.track == timelineState.madeUniqueTrack &&
                rollTarget.clip == timelineState.madeUniqueClip &&
                rollTarget.patternId == timelineState.madeUniqueFrom) {
                rollTarget.patternId = timelineState.madeUniqueTo;
                }
                timelineState.madeUniqueTrack = -1;
        }

        // Double-click on a MIDI clip: show it in the piano roll.
        if (timelineState.openRollTrack >= 0 && timelineState.openRollClip >= 0) {
            const auto ti = static_cast<std::size_t>(timelineState.openRollTrack);
            const auto ci = static_cast<std::size_t>(timelineState.openRollClip);
            if (ti < mixer.trackCount() && mixer.trackAt(ti).isMidi() && !mixer.trackAt(ti).isRemoved() &&
                ci < mixer.trackAt(ti).midi->instances().size()) {
                const std::uint32_t pid = mixer.trackAt(ti).midi->instances()[ci].patternId;
                if (patternStore.valid(pid)) {
                    rollTarget = {true, timelineState.openRollTrack, timelineState.openRollClip, pid};
                    if (panelState.isFloating(aura::ui::BottomPanelState::Tab::PianoRoll)) {
                        rollWindow.raise();   // (no-op unless the roll is in its own window)
                        panelState.floatTop = aura::ui::BottomPanelState::Tab::PianoRoll;   // already out: bring it to the front
                    } else {
                        panelState.tab = aura::ui::BottomPanelState::Tab::PianoRoll;
                        panelState.collapsed = false;
                    }
                    rollFocusPending = true;
                }
            }
        }
        timelineState.openRollTrack = -1;
        timelineState.openRollClip = -1;

        // Find the target clip again (clips can be moved, split, deleted or undone). If it is gone,
        // the piano roll goes back to empty.
        MidiPattern* rollPattern = nullptr;
        MidiClipInstance rollInstance{};
        if (rollTarget.open) {
            const auto ti = static_cast<std::size_t>(rollTarget.track);
            bool found = false;
            if (ti < mixer.trackCount() && mixer.trackAt(ti).isMidi() && !mixer.trackAt(ti).isRemoved() &&
                patternStore.valid(rollTarget.patternId)) {
                const auto& insts = mixer.trackAt(ti).midi->instances();
                const auto ci = static_cast<std::size_t>(rollTarget.clip);
                if (ci < insts.size() && insts[ci].patternId == rollTarget.patternId) {
                    found = true;
                } else {
                    for (std::size_t k = 0; k < insts.size(); ++k) {
                        if (insts[k].patternId == rollTarget.patternId) {
                            rollTarget.clip = static_cast<int>(k);
                            found = true;
                            break;
                        }
                    }
                }
                if (found) rollInstance = insts[static_cast<std::size_t>(rollTarget.clip)];
            }
            if (found) rollPattern = &patternStore.pattern(rollTarget.patternId);
            else rollTarget = RollTarget{};
        }

        // Switched to another pattern: drop the old selection and start undo tracking for the new one.
        // Otherwise, an undo / redo may have changed the notes: take them as the new baseline so
        // the edit detector below does not record them as a fresh edit.
        const std::uint32_t activePatternId = rollPattern != nullptr ? rollTarget.patternId : kNoPattern;
        if (activePatternId != committedPatternId) {
            if (committedPatternId != kNoPattern && patternStore.valid(committedPatternId)) {
                for (MidiNote& n : patternStore.pattern(committedPatternId).notesMutable()) n.selected = false;
            }
            rollState.drag = aura::ui::PianoRollState::Drag::None;
            rollState.dragNote = aura::ui::PianoRollState::kNoNote;
            committedPatternId = activePatternId;
            committedNotes = rollPattern != nullptr ? notesWithoutSelection(rollPattern->notes())
                                                    : std::vector<MidiNote>{};
        } else if (rollPattern != nullptr &&
                   (undoStack.undoCount() != undoCountBefore || undoStack.redoCount() != redoCountBefore)) {
            committedNotes = notesWithoutSelection(rollPattern->notes());
            rollPattern->notesMutable() = committedNotes;   // also clears the selection
        }

        // Start, type into, and finish a track rename.
        {
            const auto endRename = [&](bool keep) {
                if (keep && timelineState.renameTrack >= 0 && timelineState.renameInMixer &&
                    static_cast<std::size_t>(timelineState.renameTrack) >= mixer.trackCount()) {
                    const std::size_t bus = static_cast<std::size_t>(timelineState.renameTrack) - mixer.trackCount();
                    const bool blank = timelineState.renameText.find_first_not_of(' ') == std::string::npos;
                    if (bus < mixer.returnBusCount() && !blank && timelineState.renameText != mixer.busName(bus)) {
                        undoStack.execute(std::make_unique<RenameReturnBusCommand>(
                            mixer, bus, mixer.busCustomName(bus), timelineState.renameText));
                    }
                } else if (keep && timelineState.renameTrack >= 0 &&
                    static_cast<std::size_t>(timelineState.renameTrack) < mixer.trackCount()) {
                    MixerTrack& t = mixer.trackAt(static_cast<std::size_t>(timelineState.renameTrack));
                    const bool blank = timelineState.renameText.find_first_not_of(' ') == std::string::npos;
                    if (!t.isRemoved() && !blank && timelineState.renameText != t.track->name()) {
                        undoStack.execute(std::make_unique<RenameTrackCommand>(
                            *t.track, t.track->name(), timelineState.renameText));
                    }
                }
                timelineState.renameTrack = -1;
                timelineState.renameCommit = false;
                timelineState.renameDragging = false;
                timelineState.renameInMixer = false;
                window.setTextInput(false);
            };

            if (timelineState.renameRequest >= 0) {
                const auto ti = static_cast<std::size_t>(timelineState.renameRequest);
                if (timelineState.renameTrack >= 0) endRename(true);
                const bool isBusStrip = timelineState.renameInMixer && ti >= mixer.trackCount() &&
                                        ti - mixer.trackCount() < mixer.returnBusCount();
                if (isBusStrip || (ti < mixer.trackCount() && !mixer.trackAt(ti).isRemoved())) {
                    timelineState.renameTrack = timelineState.renameRequest;
                    renameStartTracks = mixer.trackCount();
                    timelineState.renameText = isBusStrip ? mixer.busName(ti - mixer.trackCount())
                                                          : mixer.trackAt(ti).track->name();
                    aura::ui::textedit::selectAll(timelineState.renameText, timelineState.renameCursor,
                                                  timelineState.renameAnchor);   // typing replaces the old name
                    timelineState.renameDragging = false;
                    timelineState.renameCommit = false;
                    window.setTextInput(true);
                }
                timelineState.renameRequest = -1;
            } else if (timelineState.renameTrack >= 0) {
                const std::size_t rt = static_cast<std::size_t>(timelineState.renameTrack);
                const bool onBus = timelineState.renameInMixer && rt >= mixer.trackCount();
                const bool gone = onBus
                    ? (mixer.trackCount() != renameStartTracks || rt - mixer.trackCount() >= mixer.returnBusCount())
                    : (mixer.trackCount() != renameStartTracks && timelineState.renameInMixer) ||
                      rt >= mixer.trackCount() || mixer.trackAt(rt).isRemoved();
                if (gone) {
                    endRename(false);
                } else if (rawMouse.deselectPressed) {          // Esc: cancel
                    endRename(false);
                } else if (rawMouse.enterKey || timelineState.renameCommit ||
                           trackMenuState.open || settingsState.open) {
                    endRename(true);
                } else {
                    namespace te = aura::ui::textedit;
                    std::string& txt = timelineState.renameText;
                    std::size_t& cur = timelineState.renameCursor;
                    std::size_t& anc = timelineState.renameAnchor;
                    cur = std::min(cur, txt.size());
                    anc = std::min(anc, txt.size());
                    const bool extend = rawMouse.shiftHeld;

                    // Mouse: click puts the cursor there, drag selects, double-click selects all.
                    const auto stopAt = [&](float mx) {
                        const float rel = mx - timelineState.renameOriginX;
                        std::size_t best = 0;
                        float bestD = 1.0e9f;
                        for (std::size_t k = 0; k < timelineState.renameStops.size(); ++k) {
                            const float d = std::fabs(timelineState.renameStopW[k] - rel);
                            if (d < bestD) { bestD = d; best = timelineState.renameStops[k]; }
                        }
                        return best;
                    };
                    const bool inBox = rawMouse.x >= timelineState.renameBoxX &&
                                       rawMouse.x <= timelineState.renameBoxX + timelineState.renameBoxW &&
                                       rawMouse.y >= timelineState.renameBoxY &&
                                       rawMouse.y <= timelineState.renameBoxY + timelineState.renameBoxH;
                    // In a mixer strip the box is the mixer's: its update() reports the mouse relative to it.
                    aura::ui::MixerState* mixerBox = nullptr;
                    if (timelineState.renameInMixer) {
                        aura::ui::MixerState& detached = detachedMixer.mixerState();
                        if (detached.renameBoxW > 0.0f) mixerBox = &detached;
                        else if (mixerState.renameBoxW > 0.0f) mixerBox = &mixerState;
                    }
                    if (mixerBox != nullptr) {
                        const auto byteAt = [&]() {
                            return aura::ui::MixerWidget::renameByteAt(renderer.font(), txt, cur,
                                                                       mixerBox->renameBoxW, mixerBox->renameMouseX);
                        };
                        if (mixerBox->renamePress) {
                            cur = byteAt();
                            if (mixerBox->renameDouble) te::selectAll(txt, cur, anc);
                            else if (!extend) anc = cur;
                            timelineState.renameDragging = !mixerBox->renameDouble;
                        } else if (timelineState.renameDragging && mixerBox->renameHeld) {
                            cur = byteAt();
                        }
                    } else if (!timelineState.renameInMixer && !timelineState.renameStops.empty()) {
                        if (rawMouse.leftPressed && inBox) {
                            cur = stopAt(rawMouse.x);
                            if (rawMouse.leftDoubleClicked) te::selectAll(txt, cur, anc);
                            else if (!extend) anc = cur;
                            timelineState.renameDragging = !rawMouse.leftDoubleClicked;
                        } else if (timelineState.renameDragging && rawMouse.leftDown) {
                            cur = stopAt(rawMouse.x);
                        }
                    }
                    // (The button of a mixer box is read in that widget's window, not the main one.)
                    const bool buttonDown = timelineState.renameInMixer ? (mixerBox != nullptr && mixerBox->renameHeld)
                                                                        : rawMouse.leftDown;
                    if (!buttonDown) timelineState.renameDragging = false;
                    if (mixerBox != nullptr) mixerBox->renamePress = mixerBox->renameHeld = false;

                    // Keyboard.
                    if (rawMouse.selectAllPressed) te::selectAll(txt, cur, anc);
                    if ((rawMouse.copyPressed || rawMouse.cutPressed) && te::hasSelection(cur, anc)) {
                        window.setClipboardText(te::selectedText(txt, cur, anc));
                        if (rawMouse.cutPressed) te::eraseSelection(txt, cur, anc);
                    }
                    if (rawMouse.pastePressed) te::insert(txt, cur, anc, window.clipboardText().c_str(), 31);
                    if (rawMouse.text[0] != '\0') te::insert(txt, cur, anc, rawMouse.text, 31);   // the name holds 31 bytes
                    if (rawMouse.backspaceKey) te::backspace(txt, cur, anc);
                    if (rawMouse.deleteKey) te::del(txt, cur, anc);
                    if (rawMouse.leftKey) te::moveLeft(txt, cur, anc, extend);
                    if (rawMouse.rightKey) te::moveRight(txt, cur, anc, extend);
                    if (rawMouse.homeKey) te::moveHome(cur, anc, extend);
                    if (rawMouse.endKey) te::moveEnd(txt, cur, anc, extend);
                }
            }
        }

        // The "+ lane" list's search row: typed text, Backspace and paste edit the filter; the text box is on while the list is open.
        if (timelineState.autoPickTrack >= 0) {
            std::string& f = timelineState.autoPickFilter;
            const auto popChar = [&f] {   // one whole UTF-8 character
                while (!f.empty() && (static_cast<unsigned char>(f.back()) & 0xC0) == 0x80) f.pop_back();
                if (!f.empty()) f.pop_back();
            };
            if (rawMouse.pastePressed) {
                for (const char ch : window.clipboardText()) if (static_cast<unsigned char>(ch) >= 32) f += ch;
            }
            if (rawMouse.text[0] != '\0') f += rawMouse.text;
            if (rawMouse.backspaceKey) popChar();
            while (f.size() > 40) popChar();   // (the box is a search word, not a document)
        }
        if ((timelineState.autoPickTrack >= 0) != pickTyping) {
            pickTyping = timelineState.autoPickTrack >= 0;
            if (pickTyping || (timelineState.renameTrack < 0 && browserState.editCard < 0 && !inspectorTyping)) window.setTextInput(pickTyping);
        }

        if (leftPanelState.floating) {
            SidePanel::updateFloating(leftPanelState, SidePanel::Side::Left,
                                      floatOwner == FloatOwner::Left ? floatMouse : mouse, viewW, viewH);
        } else {
            SidePanel::update(
                leftPanelState, mouse, layout.leftPanel, layout.leftResizeHandle,
                layout.leftPanelMinW, layout.leftPanelMaxW);
        }
        // Browser: tabs, file list, dragging a file out.
        {
            using aura::ui::RectPx;
            RectPx body{};
            if (leftPanelState.floating) {
                body = SidePanel::floatingBodyRect(SidePanel::floatingRect(leftPanelState, SidePanel::Side::Left, viewW, viewH));
            } else if (layout.leftPanelVisible && !layout.leftCollapsed) {
                body = SidePanel::contentRect(layout.leftPanel, false);
            }
            const aura::ui::MouseInputState& bm =
                (leftPanelState.floating && floatOwner == FloatOwner::Left) ? floatMouse : mouse;
            // CLIPS tab: the cards are rebuilt from the project a few times a second.
            if (browserState.tab == aura::ui::BrowserState::Tab::Clips && body.w > 8.0f) {
                browserState.sinceCards += dtSec;
                if (browserState.sinceCards >= aura::ui::BrowserWidget::kRebuildSec) {
                    aura::ui::BrowserWidget::rebuildCards(
                        browserState, patternStore, mixer, audioPool, std::max(1.0, static_cast<double>(transport.beatsPerBar())),
                        static_cast<double>(transport.beatsToFrames(1.0, static_cast<double>(engine.sampleRate()))));
                }
            }
            aura::ui::BrowserWidget::update(browserState, bm, rawMouse, dtSec, body);

            // The pattern-name box needs typed characters; the track-name box turns them on for itself.
            if ((browserState.editCard >= 0) != browserTyping) {
                browserTyping = browserState.editCard >= 0;
                if (browserTyping || timelineState.renameTrack < 0) window.setTextInput(browserTyping);
            }
            if (browserState.renameReady) {
                browserState.renameReady = false;
                if (patternStore.valid(browserState.renamePatternId)) {
                    patternStore.setName(browserState.renamePatternId, browserState.renameText);
                    browserState.sinceCards = 1000.0f;
                }
            }
            if (browserState.duplicateReady) {
                browserState.duplicateReady = false;
                const std::uint32_t id = patternStore.clone(browserState.duplicatePatternId);
                if (id == kNoPattern) {
                    toastState.push("No room for more patterns.", aura::ui::ToastLevel::Warning);
                } else {
                    browserState.sinceCards = 1000.0f;
                    browserState.selectPatternId = static_cast<int>(id);
                }
            }
            // Delete: only a pattern no clip plays (undoable). It is hidden, not freed.
            if (browserState.deleteReady) {
                browserState.deleteReady = false;
                const std::uint32_t id = browserState.deletePatternId;
                if (patternStore.valid(id) && !patternStore.isRemoved(id)) {
                    int uses = 0;
                    for (std::size_t t = 0; t < mixer.trackCount(); ++t) {
                        const MixerTrack& mt = mixer.trackAt(t);
                        if (mt.isRemoved() || !mt.isMidi()) continue;
                        for (const MidiClipInstance& ci : mt.midi->instances()) uses += (ci.patternId == id) ? 1 : 0;
                    }
                    if (uses > 0) {
                        toastState.push(patternStore.name(id) + " is used by " + std::to_string(uses) +
                                        (uses == 1 ? " clip" : " clips") + ". Delete those clips first.",
                                        aura::ui::ToastLevel::Warning);
                    } else {
                        undoStack.execute(std::make_unique<RemovePatternCommand>(patternStore, id, patternStore.name(id)));
                        browserState.sinceCards = 1000.0f;
                    }
                }
            }

            // Where a dragged file would land (shown on the timeline), and the drop itself.
            const double beatsPerBar = std::max(1.0, static_cast<double>(transport.beatsPerBar()));
            const double step = aura::ui::TimelineWidget::snapStepBeats(timelineState.snapIndex, beatsPerBar);
            const auto snapped = [step](double b) { return step > 0.0 ? std::round(b / step) * step : b; };
            timelineState.dropTrack = -1;
            if (browserState.dragging && floatOwner == FloatOwner::None) {
                const auto t = aura::ui::TimelineWidget::dropTargetAt(
                    timelineState, layout.timeline, mixer.trackCount(), &mixer, rawMouse.x, rawMouse.y);
                // An audio file or audio card shows on audio lanes, a pattern card on MIDI lanes.
                const bool patternDrag = browserState.dragPatternId >= 0;
                if (t.valid && t.midi == patternDrag) {
                    timelineState.dropTrack = static_cast<int>(t.track);
                    timelineState.dropBeat = snapped(t.beat);
                }
            }
            // "+ new pattern": an empty pattern in the list (no undo: patterns are never freed).
            if (browserState.newPatternReady) {
                browserState.newPatternReady = false;
                const std::uint32_t id = patternStore.add("Pattern " + std::to_string(patternStore.count() + 1));
                if (id == kNoPattern) {
                    toastState.push("No room for more patterns.", aura::ui::ToastLevel::Warning);
                } else {
                    patternStore.publish(id);
                    browserState.sinceCards = 1000.0f;   // show it at once
                }
            }
            // A pattern card let go over a MIDI lane: a clip of that pattern, as long as the pattern.
            if (browserState.dropPatternReady) {
                browserState.dropPatternReady = false;
                const auto t = aura::ui::TimelineWidget::dropTargetAt(
                    timelineState, layout.timeline, mixer.trackCount(), &mixer, browserState.dropX, browserState.dropY);
                const auto pid = static_cast<std::uint32_t>(std::max(0, browserState.dropPatternId));
                if (floatOwner == FloatOwner::None && t.valid && patternStore.valid(pid)) {
                    if (!t.midi) {
                        toastState.push("Patterns go on MIDI tracks, not audio tracks.", aura::ui::ToastLevel::Warning);
                    } else {
                        MidiTrack& mt = *mixer.trackAt(t.track).midi;
                        const std::vector<MidiClipInstance> before = mt.instances();
                        const double start = snapped(t.beat);
                        double room = std::numeric_limits<double>::max();   // up to the next clip
                        bool inside = false;
                        for (const MidiClipInstance& c : before) {
                            if (start >= c.startBeat && start < c.endBeat()) inside = true;
                            else if (c.startBeat > start) room = std::min(room, c.startBeat - start);
                        }
                        const double len = std::min(
                            aura::ui::BrowserWidget::patternBars(patternStore.pattern(pid), beatsPerBar) * beatsPerBar, room);
                        constexpr double kMinDropBeats = 0.25;
                        if (inside || len < kMinDropBeats) {
                            toastState.push("No room for the pattern there.", aura::ui::ToastLevel::Warning);
                        } else {
                            std::vector<MidiClipInstance> after = before;
                            after.push_back(MidiClipInstance{pid, start, len, 0.0});
                            undoStack.execute(std::make_unique<SetMidiInstancesCommand>(mt, before, std::move(after), "Add Clip"));
                            timelineState.selTrack = static_cast<int>(t.track);
                            timelineState.selClip = static_cast<int>(before.size());
                            toastState.push("Added " + patternStore.name(pid));
                        }
                    }
                }
            }
            // A dropped audio file becomes a clip on a track (its samples are in the pool).
            const auto addDroppedClip = [&](std::size_t track, double beat,
                                            const std::shared_ptr<const AudioClipData>& loaded, const std::string& name) {
                const AudioClipData* data = loaded.get();
                if (data == nullptr) return;
                AudioTrack& tr = *mixer.trackAt(track).track;
                std::vector<AudioClip> before = tr.clips();
                std::vector<AudioClip> after = before;
                after.push_back(AudioClip{
                    .data = data,
                    .timelineStartFrame = transport.beatsToFrames(beat, static_cast<double>(engine.sampleRate())),
                    .sourceOffsetFrame = 0,
                    .lengthFrames = data->frameCount()});
                undoStack.execute(std::make_unique<SetTrackClipsCommand>(tr, std::move(before), std::move(after), "Add Clip"));
                timelineState.selTrack = static_cast<int>(track);
                timelineState.selClip = static_cast<int>(tr.clips().size()) - 1;
                toastState.push("Added " + name);
            };
            // A recorded take has loaded (`data`) or failed (nullptr). The takes of one Record press wait for each other,
            // then go onto their tracks as one undo step.
            const auto recordedFinished = [&](const PendingDrop& d, const AudioClipData* data) {
                RecordGroup& grp = recordGroups[d.group];
                if (data != nullptr) grp.ready.push_back(RecordedTake{d, data});
                if (grp.waiting > 0) --grp.waiting;
                if (grp.waiting > 0) return;
                const std::vector<RecordedTake> ready = std::move(grp.ready);
                recordGroups.erase(d.group);
                std::vector<SetTracksClipsCommand::Entry> entries;
                std::vector<const RecordedTake*> placed;
                for (const RecordedTake& rt : ready) {
                    const PendingDrop& rd = rt.drop;
                    if (rd.generation != projectGeneration || rd.track >= mixer.trackCount() || mixer.trackAt(rd.track).isRemoved() ||
                        mixer.trackAt(rd.track).isMidi() || mixer.trackAt(rd.track).track.get() != rd.trackPtr) {
                        toastState.push(rd.name + " was loaded, but its track is gone.", aura::ui::ToastLevel::Warning);
                        continue;
                    }
                    AudioTrack& tr = *mixer.trackAt(rd.track).track;
                    std::vector<AudioClip> before = tr.clips();
                    std::vector<AudioClip> after = before;
                    after.push_back(AudioClip{
                        .data = rt.data,
                        .timelineStartFrame = rd.startFrame,
                        .sourceOffsetFrame = rd.skipFrames,
                        .lengthFrames = rt.data->frameCount() - rd.skipFrames});
                    entries.push_back(SetTracksClipsCommand::Entry{&tr, std::move(before), std::move(after)});
                    placed.push_back(&rt);
                }
                if (entries.empty()) return;
                undoStack.execute(std::make_unique<SetTracksClipsCommand>(std::move(entries), "Record"));   // (all takes: one undo step)
                const PendingDrop& last = placed.back()->drop;
                timelineState.selTrack = static_cast<int>(last.track);
                timelineState.selClip = static_cast<int>(mixer.trackAt(last.track).track->clips().size()) - 1;
                for (const RecordedTake* rt : placed) {
                    const PendingDrop& rd = rt->drop;
                    toastState.push(rd.lostFrames > 0
                                        ? "Recorded " + rd.name + ", but the input lost some sound (" + std::to_string(rd.lostFrames) + " frames)."
                                        : "Recorded " + rd.name,
                                    rd.lostFrames > 0 ? aura::ui::ToastLevel::Warning : aura::ui::ToastLevel::Info);
                }
            };
            // Files the worker thread has finished reading.
            for (AudioLoader::Result& r : audioLoader.takeFinished()) {
                const auto it = std::find_if(pendingDrops.begin(), pendingDrops.end(),
                                             [&](const PendingDrop& d) { return d.id == r.id; });
                if (it == pendingDrops.end()) continue;
                const PendingDrop d = *it;
                pendingDrops.erase(it);
                std::string why = r.error;
                std::shared_ptr<const AudioClipData> loaded;
                if (r.data.has_value()) loaded = audioPool.adoptLoaded(r.path, std::move(*r.data), engine.sampleRate(), why);
                if (loaded == nullptr) {
                    toastState.push(why.empty() ? "Could not load " + d.name : why, aura::ui::ToastLevel::Error);
                    if (d.recorded) recordedFinished(d, nullptr);
                } else if (d.generation != projectGeneration || d.track >= mixer.trackCount() ||
                           mixer.trackAt(d.track).isRemoved() || mixer.trackAt(d.track).isMidi() ||
                           mixer.trackAt(d.track).track.get() != d.trackPtr) {
                    toastState.push(d.name + " was loaded, but its track is gone.", aura::ui::ToastLevel::Warning);
                    if (d.recorded) recordedFinished(d, nullptr);
                } else if (d.recorded) {
                    const AudioClipData* data = loaded.get();
                    if (data->frameCount() <= d.skipFrames) {
                        toastState.push("Nothing was recorded.", aura::ui::ToastLevel::Warning);
                        recordedFinished(d, nullptr);
                    } else {
                        recordedFinished(d, data);
                    }
                } else {
                    addDroppedClip(d.track, d.beat, loaded, d.name);
                }
            }
            if (browserState.dropReady) {
                browserState.dropReady = false;
                const auto t = aura::ui::TimelineWidget::dropTargetAt(
                    timelineState, layout.timeline, mixer.trackCount(), &mixer, browserState.dropX, browserState.dropY);
                if (floatOwner == FloatOwner::None && t.valid) {
                    const std::string path = browserState.dropPath;
                    const std::string name = std::filesystem::path(path).filename().string();
                    if (t.midi) {
                        toastState.push("Audio files go on audio tracks, not MIDI tracks.", aura::ui::ToastLevel::Warning);
                    } else if (const std::shared_ptr<const AudioClipData> cached = audioPool.find(path)) {
                        addDroppedClip(t.track, snapped(t.beat), cached, name);   // loaded before: at once
                    } else {
                        std::string why;
                        if (!audioPool.precheck(path, why)) {
                            toastState.push(why, aura::ui::ToastLevel::Error);
                        } else {
                            // Read on the worker thread; the clip is added when it is done (below).
                            pendingDrops.push_back(PendingDrop{audioLoader.request(audioPool.normalise(path), engine.sampleRate()),
                                                               projectGeneration, t.track,
                                                               mixer.trackAt(t.track).track.get(), snapped(t.beat), name});
                            toastState.push("Loading " + name + "...");
                        }
                    }
                }
            }
        }
        // ---- Save (Ctrl+S), Save As (Ctrl+Shift+S) and open (Ctrl+O, or double-click a .aura file) ----
        // Writes the project to `target`. On failure nothing about the project changes.
        const auto saveTo = [&](const std::filesystem::path& target) -> bool {
            const std::string oldPath = projectPath, oldName = projectName;
            projectPath = target.string();
            projectName = target.stem().string();
            std::size_t skipped = 0;
            const ProjectSession session = captureNow(&skipped);
            const ProjectSaveResult saved = saveProjectToFile(session, projectPath);
            if (saved) {
                savedJson = projectToJson(session);
                projectDirty = false;
                showProjectTitle();
                toastState.push("Saved " + target.filename().string() +
                                (skipped > 0 ? " (" + std::to_string(skipped) + " clip(s) could not be saved)" : ""),
                                skipped > 0 ? aura::ui::ToastLevel::Warning : aura::ui::ToastLevel::Info);
                aura::ui::BrowserWidget::rescan(browserState);
                return true;
            }
            projectPath = oldPath;
            projectName = oldName;
            toastState.push("Could not save: " + saved.error, aura::ui::ToastLevel::Error);
            return false;
        };
        if (mouse.savePressed) {
            namespace fs = std::filesystem;
            fs::path target = projectPath;
            if (target.empty()) {   // first save: untitled.aura in the browser's folder, never over an existing file
                const fs::path base = browserState.root.empty() ? fs::path(".") : fs::path(browserState.root);
                target = fs::absolute(base / "untitled.aura");
                std::error_code ec;
                for (int n = 2; fs::exists(target, ec) && n < 1000; ++n) {
                    target = fs::absolute(base / ("untitled " + std::to_string(n) + ".aura"));
                }
            }
            (void)saveTo(target);
        }
        if (projectDialog.mode == aura::ui::ProjectDialogState::Mode::SaveAs && projectDialog.saveReady) {
            namespace fs = std::filesystem;
            projectDialog.saveReady = false;
            std::string name = projectDialog.text;
            while (!name.empty() && name.back() == ' ') name.pop_back();
            while (!name.empty() && name.front() == ' ') name.erase(name.begin());
            if (name.size() > 5 && name.compare(name.size() - 5, 5, ".aura") == 0) name.resize(name.size() - 5);
            if (name.empty() || name == "." || name == ".." || name.find('/') != std::string::npos) {
                projectDialog.error = "Type a name without / in it.";
            } else {
                const fs::path target = fs::absolute(fs::path(projectDialog.dir) / (name + ".aura"));
                std::error_code ec;
                const bool exists = fs::exists(target, ec);
                const bool sameFile = exists && !projectPath.empty() && fs::equivalent(target, projectPath, ec);
                if (exists && !sameFile && !(projectDialog.overwriteAsk && projectDialog.askedName == name)) {
                    projectDialog.overwriteAsk = true;   // ask once: Enter again replaces it
                    projectDialog.askedName = name;
                    projectDialog.error = name + ".aura exists. Press Enter again to replace it.";
                } else if (saveTo(target)) {
                    aura::ui::ProjectDialog::close(projectDialog);
                }
            }
        }
        if (projectDialog.mode == aura::ui::ProjectDialogState::Mode::Open && projectDialog.openReady) {
            projectDialog.openReady = false;
            if (projectDialog.selected >= 0 && static_cast<std::size_t>(projectDialog.selected) < projectDialog.items.size()) {
                browserState.openPath = projectDialog.items[static_cast<std::size_t>(projectDialog.selected)].path;
                browserState.openReady = true;   // the same path as a double-click in the browser
            }
            aura::ui::ProjectDialog::close(projectDialog);
        }

        if (browserState.openReady) {
            browserState.openReady = false;
            const std::string path = browserState.openPath;
            std::cerr << "AURA: opening " << path << "\n";
            const std::string name = std::filesystem::path(path).filename().string();
            const bool dirty = projectToJson(captureNow()) != savedJson;
            if (dirty && pendingOpen != path) {
                // Opening replaces everything: ask once (the same double-click again confirms).
                pendingOpen = path;
                pendingOpenSec = 6.0f;
                toastState.push("Unsaved changes. Open " + name + " again (double-click it, or Ctrl+O) to discard them, or press Ctrl+S first.", aura::ui::ToastLevel::Warning);
            } else {
                pendingOpen.clear();
                pianoReleaseAll();
                const OpenProjectResult opened = openProject(
                    path, mixer, patternStore, transport, audioPool, engine.sampleRate(),
                    [&engine]() { engine.stop(); }, [&engine]() { engine.start(); });
                if (!opened.ok) {
                    std::cerr << "AURA: could not open: " << opened.error << "\n";
                    toastState.push(opened.error, aura::ui::ToastLevel::Error);
                } else {
                    // Everything the UI remembered about the old tracks is stale.
                    timelineState.selTrack = -1;
                    clearTrackEditing();
                    timelineState.hasSel = false;
                    timelineState.hasLoop = opened.loop.has;
                    timelineState.loopOn = opened.loop.on;
                    timelineState.autoRecord = opened.autoRecord;
                    timelineState.loopStartBeat = opened.loop.startBeat;
                    timelineState.loopEndBeat = opened.loop.endBeat;
                    rollTarget = RollTarget{};
                    undoStack.clear();
                    ++projectGeneration;
                    projectPath = path;
                    projectName = std::filesystem::path(path).stem().string();
                    savedJson = projectToJson(captureNow());
                    projectDirty = false;
                    showProjectTitle();
                    toastState.push("Opened " + name + (opened.warning.empty() ? "" : ": " + opened.warning),
                                    opened.warning.empty() ? aura::ui::ToastLevel::Info : aura::ui::ToastLevel::Warning);
                }
            }
        }
        if (quitConfirmSec > 0.0f) quitConfirmSec -= dtSec;
        // The title shows "*" while there are unsaved changes. Looked at every second or so (building the
        // project description costs a little), and not in the middle of a drag, a render or the Save/Open box.
        dirtyCheckSec -= dtSec;
        if (dirtyCheckSec <= 0.0f && !rawMouse.leftDown && renderJob == nullptr &&
            projectDialog.mode == aura::ui::ProjectDialogState::Mode::None) {
            dirtyCheckSec = 1.5f;
            const bool dirty = projectToJson(captureNow()) != savedJson;
            if (dirty != projectDirty) {
                projectDirty = dirty;
                showProjectTitle();
            }
        }
        if (pendingOpenSec > 0.0f) {
            pendingOpenSec -= dtSec;
            if (pendingOpenSec <= 0.0f) pendingOpen.clear();
        }

        if (rightPanelState.floating) {
            SidePanel::updateFloating(rightPanelState, SidePanel::Side::Right,
                                      floatOwner == FloatOwner::Right ? floatMouse : mouse, viewW, viewH);
        } else {
            SidePanel::update(
                rightPanelState, mouse, layout.rightPanel, layout.rightResizeHandle,
                layout.rightPanelMinW, layout.rightPanelMaxW);
        }

        // Floating tabs: title bar, edges, DOCK. A press there (or a drag) is not for the widgets inside.
        aura::ui::MouseInputState tabMouse[aura::ui::BottomPanelState::kTabCount];   // what each tab's widgets get
        for (int i = 0; i < aura::ui::BottomPanelState::kTabCount; ++i) {
            const BTab t = aura::ui::BottomPanelState::tabAt(i);
            if (!panelState.isFloatingInApp(t)) continue;
            aura::ui::MouseInputState mm = (floatOwner == FloatOwner::Bottom && ownerTab == t) ? floatMouse : mouse;
            const bool owns = aura::ui::BottomPanel::updateFloating(
                panelState, t, rollState, mm, window.drawableWidth(), window.drawableHeight());
            if (owns) {
                mm.x = mm.y = -10000.0f;
                mm.leftDown = mm.leftPressed = mm.leftReleased = false;
                mm.leftDoubleClicked = mm.rightPressed = false;
                mm.wheelX = mm.wheelY = 0.0f;
            }
            tabMouse[i] = mm;
        }
        // The docked part: the tab strip with the tabs that are left, and the showing tab.
        if (!panelState.allFloating()) {
            aura::ui::BottomPanel::update(panelState, rollState, mouse, layout.mixer, layout.resizeHandle,
                                          layout.panelMinH, layout.panelMaxH);
        }

        if (leftAutoFolded) leftPanelState.collapsed = false;
        if (rightAutoFolded) rightPanelState.collapsed = false;
        if (bottomAutoFolded) panelState.collapsed = false;

        // Save the panel layout when it changes. Not while a grip is being dragged, so the
        // file is written once, when the drag ends.
        const bool floatDragging = panelState.anyFloatDrag() ||
            leftPanelState.floatDrag != aura::ui::SidePanelState::FloatDrag::None ||
            rightPanelState.floatDrag != aura::ui::SidePanelState::FloatDrag::None;
        // The mixer window's rect: remembered once it has stayed put for a moment (a drag across the
        // screen would otherwise write the file on every step).
        const auto trackWindowRect = [&](bool isOpen, auto&& placementOf, aura::ui::AppSettings::FloatPlace& place,
                                         aura::ui::AppSettings::FloatPlace& seen, std::uint64_t& movedMs) {
            if (!isOpen) return;
            aura::ui::AppSettings::FloatPlace cur;
            placementOf(cur.x, cur.y, cur.w, cur.h);
            cur.pinned = place.pinned;   // not part of the placement: kept as it is
            if (!aura::ui::OsWindow::positionIsReliable()) {   // native Wayland: keep the old position, save the size
                cur.x = place.x;
                cur.y = place.y;
            }
            const std::uint64_t nowMs = SDL_GetTicks64();
            if (!(cur == seen)) {
                seen = cur;
                movedMs = nowMs;
            } else if (nowMs - movedMs >= 400) {
                place = cur;
            }
        };
        // The pin buttons change the window itself; remember it (saved with the placement).
        // (Not where SDL cannot pin: a run on native Wayland must not erase the saved choice.)
        if (aura::ui::OsWindow::alwaysOnTopWorks()) {
            if (detachedMixer.isOpen()) mixerWinPlace.pinned = detachedMixer.alwaysOnTop();
            if (rollWindow.isOpen()) rollWinPlace.pinned = rollWindow.alwaysOnTop();
        }
        trackWindowRect(detachedMixer.isOpen(), [&](int& x, int& y, int& w, int& h) { detachedMixer.placement(x, y, w, h); },
                        mixerWinPlace, mixerWinSeen, mixerWinMovedMs);
        trackWindowRect(rollWindow.isOpen(), [&](int& x, int& y, int& w, int& h) { rollWindow.placement(x, y, w, h); },
                        rollWinPlace, rollWinSeen, rollWinMovedMs);
        if (!panelState.resizing && !leftPanelState.resizing && !rightPanelState.resizing && !floatDragging) {
            aura::ui::AppSettings now = settings;
            now.leftWidth = static_cast<int>(std::lround(leftPanelState.customWidthPx));
            now.rightWidth = static_cast<int>(std::lround(rightPanelState.customWidthPx));
            now.bottomHeight = static_cast<int>(std::lround(panelState.customHeightPx));
            now.leftCollapsed = leftPanelState.collapsed;
            now.rightCollapsed = rightPanelState.collapsed;
            now.bottomCollapsed = panelState.collapsed;
            now.bottomTab = aura::ui::BottomPanelState::index(panelState.tab);
            now.snapIndex = std::min<int>(rollState.snapIndex, 2);
            now.timelineZoom = static_cast<int>(std::lround(timelineState.pxPerBeat));
            now.timelineSnap = timelineState.snapIndex;
            now.timelineFollow = timelineState.follow;
            {
                using AS = aura::ui::AppSettings;
                const auto place = [](bool floating, aura::ui::RectPx r) {
                    AS::FloatPlace f;
                    f.floating = floating;
                    f.x = static_cast<int>(std::lround(r.x));
                    f.y = static_cast<int>(std::lround(r.y));
                    f.w = static_cast<int>(std::lround(r.w));
                    f.h = static_cast<int>(std::lround(r.h));
                    return f;
                };
                for (int i = 0; i < aura::ui::BottomPanelState::kTabCount; ++i) {
                    const auto& fl = panelState.floater(aura::ui::BottomPanelState::tabAt(i));
                    now.floats[AS::kFloatMixer + i] = place(fl.floating && !fl.osWindow, fl.rect);
                }
                now.floats[AS::kOsMixer] = mixerWinPlace;
                now.floats[AS::kOsMixer].floating = detachedMixer.isOpen();
                now.floats[AS::kOsRoll] = rollWinPlace;
                now.floats[AS::kOsRoll].floating = rollWindow.isOpen();
                now.floats[AS::kFloatLeft] = place(leftPanelState.floating, leftPanelState.floatRect);
                now.floats[AS::kFloatRight] = place(rightPanelState.floating, rightPanelState.floatRect);
            }
            if (!(now == settings)) {
                settings = now;
                if (!settings.save(settingsPath)) {
                    std::cerr << "Could not save settings to " << settingsPath << '\n';
                    toastState.push("Could not save the settings.", aura::ui::ToastLevel::Warning);
                }
            }
        }

        // What a bottom tab does with the mouse and keys, in its `content` area.
        const auto updateTabContent = [&](BTab tab, aura::ui::RectPx content,
                                          const aura::ui::MouseInputState& tabIn) {
            if (content.w <= 0.0f || content.h <= 0.0f) return;
            if (tab == BTab::Fx) return;   // (handled with the inspector's FX flags, earlier in the frame)
            if (tab == BTab::PianoRoll) {
                if (rollPattern == nullptr) return;
                const std::size_t notesBefore = rollPattern->notes().size();
                const bool draggingBefore = (rollState.drag != aura::ui::PianoRollState::Drag::None);
                if (rollFocusPending) {
                    aura::ui::PianoRollWidget::focusOnClip(rollState, content, *rollPattern, rollInstance);
                    rollFocusPending = false;
                }
                // A menu choice acts like the key would: at the point the menu was opened.
                aura::ui::MouseInputState in = tabIn;
                if (rollAction != 0) {
                    in.x = rollMenuAtX;
                    in.y = rollMenuAtY;
                    in.pastePressed = (rollAction == kRollPaste);
                    in.selectAllPressed = (rollAction == kRollSelectAll);
                    in.deselectPressed = (rollAction == kRollDeselect);
                    in.copyPressed = (rollAction == kRollCopy);
                    in.cutPressed = (rollAction == kRollCut);
                    in.deletePressed = (rollAction == kRollDelete);
                    rollAction = 0;
                }
                aura::ui::PianoRollWidget::update(rollState, in, dtSec, content, *rollPattern);
                if (rollPattern->notes().size() != notesBefore ||
                    draggingBefore ||
                    rollState.drag != aura::ui::PianoRollState::Drag::None) {
                    patternStore.publish(rollTarget.patternId);
                }
                // A finished edit (drag released, delete, cut, paste) is one undo step.
                if (rollState.drag == aura::ui::PianoRollState::Drag::None &&
                    !sameNotes(rollPattern->notes(), committedNotes)) {
                    std::vector<MidiNote> after = notesWithoutSelection(rollPattern->notes());
                    undoStack.execute(std::make_unique<SetPatternNotesCommand>(
                        patternStore, rollTarget.patternId, committedNotes, after, "Edit Notes", true));
                    committedNotes = std::move(after);
                }
            } else {
                aura::ui::MixerWidget::update(mixerState, tabIn, dtSec, content, mixer, engine);
            }
        };
        // A name being edited in a mixer strip: tell the mixers which one (a click elsewhere ends the edit).
        {
            const int mixerRename = timelineState.renameInMixer ? timelineState.renameTrack : -1;
            mixerState.renameTrack = mixerRename;
            detachedMixer.setRenameTrack(mixerRename);
        }
        for (int i = 0; i < aura::ui::BottomPanelState::kTabCount; ++i) {
            const BTab t = aura::ui::BottomPanelState::tabAt(i);
            if (!panelState.isFloatingInApp(t)) continue;   // (just docked this frame: from the next frame)
            const aura::ui::RectPx frame = aura::ui::BottomPanel::floatingRect(panelState, t, window.drawableWidth(), window.drawableHeight());
            updateTabContent(t, aura::ui::BottomPanel::floatingBodyRect(aura::ui::BottomPanel::floatingInnerRect(frame), t), tabMouse[i]);
        }
        if (!panelState.allFloating() && layout.mixerVisible && !panelState.collapsed) {
            updateTabContent(panelState.tab, aura::ui::BottomPanel::contentRect(layout.mixer, false), mouse);
        }

        detachedMixer.update(dtSec, mixer, engine, osPopup.isOpen());

        // A finished fader / pan drag or M / S click in a mixer strip (docked or its own window): one undo step.
        {
            using Edit = aura::ui::MixerState::Edit;
            const auto makeStripEdit = [&](const Edit& e) {
                const std::size_t nTracks = mixer.trackCount();
                if (e.strip < nTracks) {
                    MixerTrack& t = mixer.trackAt(e.strip);
                    if (t.isRemoved()) return;
                    using K = SetTrackMixCommand::Kind;
                    const K kind = e.kind == Edit::Gain ? K::Volume : e.kind == Edit::Pan ? K::Pan
                                 : e.kind == Edit::Mute ? K::Mute : K::Solo;
                    undoStack.execute(std::make_unique<SetTrackMixCommand>(t, kind, e.from, e.to));
                } else if (e.strip - nTracks < mixer.returnBusCount() && e.kind != Edit::Solo) {
                    using K = SetBusMixCommand::Kind;
                    const K kind = e.kind == Edit::Gain ? K::Volume : e.kind == Edit::Pan ? K::Pan : K::Mute;
                    undoStack.execute(std::make_unique<SetBusMixCommand>(
                        mixer.returnBusAt(e.strip - nTracks), kind, e.from, e.to));
                }
            };
            if (mixerState.edit.ready) {
                mixerState.edit.ready = false;
                makeStripEdit(mixerState.edit);
            }
            Edit detachedEdit;
            if (detachedMixer.takeEdit(detachedEdit)) makeStripEdit(detachedEdit);
        }

        // Renaming from a strip (double-click on its name), and a click that ends the edit.
        {
            int renameAsked = mixerState.renameRequest;
            mixerState.renameRequest = -1;
            if (renameAsked < 0) detachedMixer.takeRenameRequest(renameAsked);
            if (renameAsked >= 0 && timelineState.renameRequest < 0) {
                timelineState.renameInMixer = true;
                timelineState.renameRequest = renameAsked;
            }
            const bool commitAsked = mixerState.renameCommit || detachedMixer.takeRenameCommit();
            mixerState.renameCommit = false;
            if (commitAsked && timelineState.renameInMixer) timelineState.renameCommit = true;

            // A click anywhere else in the main window (transport bar, side panels, panel tabs ...) ends
            // a mixer-strip edit too. Not on the box itself, and not on the click that is starting an edit.
            if (timelineState.renameInMixer && timelineState.renameTrack >= 0 &&
                timelineState.renameRequest < 0 &&
                rawMouse.leftPressed && !mixerState.renamePress &&
                !detachedMixer.mixerState().renamePress)
                timelineState.renameCommit = true;
        }
        if (rollWindow.isOpen()) {
            // The window's own mouse, plus the editing keys when this window has the keyboard focus
            // (keys always arrive in the main event loop).
            rollWindow.pollModifiers();
            aura::ui::MouseInputState rm = rollWindow.mouse();
            rollWindowPressed = rm.leftPressed || rm.rightPressed;
            if (osPopup.isOpen()) {   // a menu is open: this window sees no mouse
                rm = aura::ui::MouseInputState{};
                rm.x = rm.y = -10000.0f;
            }
            if (rollWindow.hasKeyboardFocus()) {
                rm.deletePressed = rollKeys.deletePressed;
                rm.copyPressed = rollKeys.copyPressed;
                rm.cutPressed = rollKeys.cutPressed;
                rm.pastePressed = rollKeys.pastePressed;
                rm.selectAllPressed = rollKeys.selectAllPressed;
                rm.deselectPressed = rollKeys.deselectPressed;
            }
            const aura::ui::RectPx whole =
                aura::ui::BottomPanel::osWindowInnerRect(rollWindow.drawableWidth(), rollWindow.drawableHeight());
            const aura::ui::RectPx rollStrip = aura::ui::BottomPanel::floatingStripRect(whole);
            const bool canPin = aura::ui::OsWindow::alwaysOnTopWorks();
            if (canPin && aura::ui::BottomPanel::osPinClicked(rm, rollStrip)) rollWindow.setAlwaysOnTop(!rollWindow.alwaysOnTop());
            aura::ui::BottomPanel::updateSnapStrip(rollState, rm, rollStrip,
                                                   canPin ? aura::ui::BottomPanel::osPinReserved() : 0.0f);
            updateTabContent(BTab::PianoRoll, aura::ui::BottomPanel::contentRect(whole), rm);
            rollWindow.endInput();
            if (rollState.menuRequest) {
                // The roll menu from this window: window pixels to a screen position.
                rollState.menuRequest = false;
                int wx = 0, wy = 0, ww = 0, wh = 0;
                rollWindow.placement(wx, wy, ww, wh);
                const int dw = rollWindow.drawableWidth(), dh = rollWindow.drawableHeight();
                if (dw > 0 && dh > 0) {
                    rollMenuOsReq = true;
                    rollMenuSX = wx + static_cast<int>(rollState.menuX * static_cast<float>(ww) / static_cast<float>(dw));
                    rollMenuSY = wy + static_cast<int>(rollState.menuY * static_cast<float>(wh) / static_cast<float>(dh));
                    rollMenuAtX = rollState.menuX;
                    rollMenuAtY = rollState.menuY;
                    rollWindowPressed = false;   // (the right-click that opens a menu is not "away from" it)
                }
            }
        }

        mouse.scrubbingTimeline = (timelineState.drag == aura::ui::TimelineState::Drag::Ruler);

        const float decayFactor = std::pow(0.02f, dtSec);
        mixer.decayMeters(decayFactor);   // tracks and return buses

        // The input level while takes run: each armed track's meter shows what its input hears.
        for (ActiveTake& t : takes) {
            if (!t.active) { t.meterL = t.meterR = 0.0f; continue; }
            float l = 0.0f;
            float r = 0.0f;
            recSessions[static_cast<std::size_t>(&t - takes.data())]->takePeaks(l, r);
            t.meterL = std::max(std::min(l, 1.0f), t.meterL * decayFactor);
            t.meterR = std::max(std::min(r, 1.0f), t.meterR * decayFactor);
        }
        aura::ui::UiSnapshot snap{};
        populateSnapshot(snap, engine, mixer);
        for (const ActiveTake& t : takes) {
            if (t.active && t.track < snap.trackCount) {
                snap.tracks[t.track].peakLeft = t.meterL;
                snap.tracks[t.track].peakRight = t.meterR;
            }
        }
        bridge.publish(snap);

        const aura::ui::UiSnapshot snapshot = bridge.read();

        bool anyMeterActive = (snap.masterPeakLeft > 0.001f) || (snap.masterPeakRight > 0.001f);
        for (std::size_t i = 0; !anyMeterActive && i < snap.trackCount; ++i) {
            if (snap.tracks[i].peakLeft > 0.001f || snap.tracks[i].peakRight > 0.001f) {
                anyMeterActive = true;
                break;
            }
        }

        const bool anyDragActive =
            (timelineState.drag != aura::ui::TimelineState::Drag::None) ||
            (mixerState.drag != aura::ui::MixerState::Drag::None) ||
            (rollState.drag != aura::ui::PianoRollState::Drag::None) ||
            panelState.resizing ||
            panelState.anyFloatDrag() ||
            leftPanelState.resizing ||
            rightPanelState.resizing ||
            leftPanelState.floatDrag != aura::ui::SidePanelState::FloatDrag::None ||
            rightPanelState.floatDrag != aura::ui::SidePanelState::FloatDrag::None ||
            mouse.scrubbingTimeline;

        aura::ui::TransportExtras transportExtras{undoStack.canUndo(), undoStack.canRedo(),
                                                  renderJob ? renderJob->fraction() : -1.0f,
                                                  timelineState.autoRecord, anyAudioTake() || !mtakes.empty(), pianoKeysOn};
        {   // the lowest key's note name, for the piano button
            static constexpr const char* kNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
            const std::string label = std::string(kNames[pianoBase % 12]) + std::to_string(pianoBase / 12 - 1);
            std::snprintf(transportExtras.pianoLabel, sizeof transportExtras.pianoLabel, "%s", label.c_str());
        }
        renderer.render(window, snapshot, metronome.isEnabled(), rawMouse, &timelineState, &mixer,
                        &mixerState, &panelState, &rollState, rollPattern, rollPattern != nullptr ? &rollInstance : nullptr,
                        &leftPanelState, &rightPanelState, &settings, settingsState.open, &patternStore,
                        trackMenuInOs ? nullptr : &trackMenuState, trackMenuItems, &browserState, &toastState,
                        transportExtras,
                        &inspectorState, &projectDialog);
        window.endFrame();
        if (rollWindow.isOpen()) {
            renderer.renderRollWindow(rollWindow, snapshot, rollState, rollPattern,
                                      rollPattern != nullptr ? &rollInstance : nullptr);
        }
        aura::ui::MixerRenameView mixerRename;
        if (timelineState.renameInMixer && timelineState.renameTrack >= 0) {
            mixerRename = aura::ui::MixerRenameView{timelineState.renameTrack, &timelineState.renameText,
                                                    timelineState.renameCursor, timelineState.renameAnchor};
        }
        detachedMixer.render(snapshot, renderer.font(), renderer.icons(), mixerRename);   // after the main swap; leaves the main context current
        if (osPopup.isOpen() && trackMenuState.open) osPopup.render(trackMenuState, trackMenuItems, renderer.font());

        const bool overVertHandle =
            (layout.resizeHandle.w > 0.0f) &&
            (layout.resizeHandle.h > 0.0f) &&
            aura::ui::pointInRect(layout.resizeHandle, mouse.x, mouse.y);
        const bool overHorizHandle =
            ((layout.leftResizeHandle.w > 0.0f && layout.leftResizeHandle.h > 0.0f &&
            aura::ui::pointInRect(layout.leftResizeHandle, mouse.x, mouse.y)) ||
            (layout.rightResizeHandle.w > 0.0f && layout.rightResizeHandle.h > 0.0f &&
            aura::ui::pointInRect(layout.rightResizeHandle, mouse.x, mouse.y)));

        // Floating panels resize from any edge or corner. The mouse here is the unmasked copy
        // (`floatMouse`): `mouse` was blanked for the widgets underneath the floating panel.
        std::uint8_t floatEdges = 0;
        {
            namespace fr = aura::ui::floatresize;
            for (int i = 0; i < aura::ui::BottomPanelState::kTabCount; ++i) {
                const auto& fl = panelState.floater(aura::ui::BottomPanelState::tabAt(i));
                if (fl.floating && !fl.osWindow && fl.drag == aura::ui::BottomPanelState::FloatDrag::Resize) floatEdges = fl.edges;
            }
            if (leftPanelState.floating && leftPanelState.floatDrag == aura::ui::SidePanelState::FloatDrag::Resize)
                floatEdges = leftPanelState.floatEdges;
            if (rightPanelState.floating && rightPanelState.floatDrag == aura::ui::SidePanelState::FloatDrag::Resize)
                floatEdges = rightPanelState.floatEdges;
            if (floatEdges == 0 && floatOwner != FloatOwner::None && !trackMenuState.open && !settingsState.open) {
                aura::ui::RectPx frame;
                float edge = 0.0f;
                if (floatOwner == FloatOwner::Bottom) {
                    frame = aura::ui::BottomPanel::floatingRect(panelState, ownerTab, viewW, viewH);
                    edge = aura::ui::BottomPanel::kFloatEdge;
                } else {
                    frame = (floatOwner == FloatOwner::Left) ? leftFrame : rightFrame;
                    edge = SidePanel::kFloatEdge;
                }
                if (aura::ui::pointInRect(frame, floatMouse.x, floatMouse.y))
                    floatEdges = fr::edgesAt(frame, edge, floatMouse.x, floatMouse.y);
            }
        }
        // 1 = up-down, 2 = left-right, 3 = top-left/bottom-right diagonal, 4 = the other diagonal
        int floatCursor = 0;
        if (floatEdges != 0) {
            namespace fr = aura::ui::floatresize;
            const bool h = (floatEdges & (fr::kLeft | fr::kRight)) != 0;
            const bool v = (floatEdges & (fr::kTop | fr::kBottom)) != 0;
            if (h && v) {
                const bool sameSign = (((floatEdges & fr::kLeft) != 0) == ((floatEdges & fr::kTop) != 0));
                floatCursor = sameSign ? 3 : 4;
            } else {
                floatCursor = h ? 2 : 1;
            }
        }

        const int desiredCursorMode =
            floatCursor != 0 ? floatCursor :
            (panelState.resizing || overVertHandle ||
             (timelineState.laneResizeCursor && !trackMenuState.open && !settingsState.open)) ? 1 :
            ((leftPanelState.resizing || rightPanelState.resizing || overHorizHandle ||
              (timelineState.trimCursor && !trackMenuState.open && !settingsState.open)) ? 2 : 0);

        if (desiredCursorMode != activeCursorMode) {
            if (desiredCursorMode == 1 && resizeCursor != nullptr) {
                SDL_SetCursor(resizeCursor);
            } else if (desiredCursorMode == 2 && resizeHorizCursor != nullptr) {
                SDL_SetCursor(resizeHorizCursor);
            } else if (desiredCursorMode == 3 && resizeDiagCursor != nullptr) {
                SDL_SetCursor(resizeDiagCursor);
            } else if (desiredCursorMode == 4 && resizeDiag2Cursor != nullptr) {
                SDL_SetCursor(resizeDiag2Cursor);
            } else if (defaultCursor != nullptr) {
                SDL_SetCursor(defaultCursor);
            }
            activeCursorMode = desiredCursorMode;
        }

        const std::uint64_t nowAfterRenderMs = SDL_GetTicks64();
        const bool keepHighFps =
        transport.isPlaying() ||
        renderJob != nullptr ||
        anyDragActive ||
        browserState.dragging ||
        !toastState.items.empty() ||   // fading out
        anyMeterActive ||
        (nowAfterRenderMs <= activeHoldUntilMs);

        pollTimeoutMs = keepHighFps ? 0 : settings.idleWaitMs;
        if (ClapPluginInstance::needsFastPump()) pollTimeoutMs = std::min(pollTimeoutMs, 16);   // a plugin window is open: its timers need us

        window.paceFrame(frameStartMs);

        prevMouseX = rawMouse.x;
        prevMouseY = rawMouse.y;
    }

    if (renderJob) renderJob->cancel();   // closing in the middle of a render: no half file left behind
    engine.stop();
    engine.setMixer(nullptr);
    engine.setTransport(nullptr);

    if (activeCursorMode != 0 && defaultCursor != nullptr) SDL_SetCursor(defaultCursor);
    if (resizeDiag2Cursor != nullptr) SDL_FreeCursor(resizeDiag2Cursor);
    if (resizeDiagCursor != nullptr) SDL_FreeCursor(resizeDiagCursor);
    if (resizeHorizCursor != nullptr) SDL_FreeCursor(resizeHorizCursor);
    if (resizeCursor != nullptr) SDL_FreeCursor(resizeCursor);

    return 0;
}

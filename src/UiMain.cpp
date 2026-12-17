#include "AudioEngine.hpp"
#include "Mixer.hpp"
#include "Transport.hpp"
#include "AudioClip.hpp"
#include "AuraVersion.hpp"
#include "MidiClip.hpp"
#include "MidiTrack.hpp"
#include "Metronome.hpp"
#include "UndoStack.hpp"
#include "ClipCommands.hpp"
#include "TrackCommands.hpp"

#include "ui/Layout2D.hpp"
#include "ui/UiRenderer.hpp"
#include "ui/UiSnapshot.hpp"
#include "ui/UiWindow.hpp"
#include "ui/TransportIndicator.hpp"
#include "ui/TimelineWidget.hpp"
#include "ui/BottomPanel.hpp"
#include "ui/SidePanel.hpp"
#include "ui/PianoRollWidget.hpp"
#include "ui/SettingsDropdown.hpp"
#include "ui/PopupMenu.hpp"
#include "ui/PopupMenuWindow.hpp"
#include "ui/TrackColours.hpp"
#include "ui/TextEdit.hpp"

#include <SDL2/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <vector>
#include <array>
#include <span>
#include <exception>
#include <string>
#include <cstring>

namespace {

void populateSnapshot(
    aura::ui::UiSnapshot& snap,
    const AudioEngine& engine,
    const Mixer& mixer
) noexcept {
    snap = engine.buildUiSnapshot();
    snap.masterGain = engine.masterGain();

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

        if (srcTrack.track != nullptr) {
            aura::ui::copyTrackName(dstTrack, srcTrack.track->name().c_str());
        } else {
            dstTrack.name[0] = '\0';
        }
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

} // namespace

int main() {
    Metronome metronome;
    metronome.setEnabled(false);

    constexpr snd_pcm_uframes_t kPeriodFrames = 512;
    AudioConfig cfg{};
    AudioEngine engine(cfg, kPeriodFrames);

    Transport transport;
    transport.setBpm(120.0);
    transport.setTimeSignature(4, 4);

    Mixer mixer;
    mixer.prepare(kPeriodFrames, static_cast<double>(engine.sampleRate()));
    MixerTrack& track1 = mixer.addTrack("Here lies the name");
    MixerTrack& track2 = mixer.addTrack("Another track");

    engine.setTransport(&transport);
    engine.setMixer(&mixer);

    const unsigned int channels = std::max(1u, engine.channels());
    std::vector<float> scratchL(kPeriodFrames, 0.0f);
    std::vector<float> scratchR(kPeriodFrames, 0.0f);

    const AudioClipData clipDataA = loadClipOrEmpty("test_a.wav");
    if (clipDataA.empty()) {
        std::cerr << "Failed to load test_a.wav or file is empty\n";
    } else {
        track1.track->addClip(AudioClip{
            .data = &clipDataA,
            .timelineStartFrame = 0,
            .sourceOffsetFrame = 0,
            .lengthFrames = clipDataA.frameCount()
        });
    }

    const AudioClipData clipDataB = loadClipOrEmpty("test_b.wav");
    if (clipDataB.empty()) {
        std::cerr << "Failed to load test_b.wav or file is empty\n";
    } else {
        track2.track->addClip(AudioClip{
            .data = &clipDataB,
            .timelineStartFrame = 0,
            .sourceOffsetFrame = 0,
            .lengthFrames = clipDataB.frameCount()
        });
    }

    metronome.prepare(static_cast<double>(engine.sampleRate()));
    std::vector<float> clickScratch(kPeriodFrames, 0.0f);

    engine.setMasterGain(1.25f);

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

    bool wasPlaying = false;

    engine.setCallback([&](std::span<float> interleavedSamples, snd_pcm_uframes_t frames) {
        std::fill(interleavedSamples.begin(), interleavedSamples.end(), 0.0f);
        const bool isPlaying = transport.isPlaying();
        if (!isPlaying) {
            if (wasPlaying) mixer.silenceMidiTracks();

            wasPlaying = false;
            return;
        }
        wasPlaying = true;

        const std::size_t n = std::min<std::size_t>(
            frames,
            std::min({scratchL.size(), scratchR.size(), clickScratch.size()})
        );
        const std::size_t startFrame = transport.advance(n);

        mixer.renderMaster(
            startFrame,
            n,
            std::span<float>(scratchL.data(), n),
                           std::span<float>(scratchR.data(), n)
        );

        metronome.renderBlock(std::span<float>(clickScratch.data(), n), transport, startFrame, n);

        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t base = i * channels;
            const float click = clickScratch[i];
            const float l = scratchL[i] + click;
            const float r = ((channels > 1) ? scratchR[i] : scratchL[i]) + click;
            interleavedSamples[base] = l;
            if (channels > 1) interleavedSamples[base + 1] = r;
        }
    });

    std::cout << "AURA (UI) v" << aura::versionString() << '\n';

    engine.start();

    const auto settingsPath = aura::ui::AppSettings::defaultPath();
    aura::ui::AppSettings settings = aura::ui::AppSettings::load(settingsPath);
    aura::ui::SettingsDropdownState settingsState;
    bool settingsHoldsMouse = false;   // the click that closed the dropdown is still held down
    aura::ui::PopupMenuState trackMenuState;
    trackMenuState.below = true;       // the button is at the top: the menu hangs below it
    bool trackMenuHoldsMouse = false;  // same, for the "+ Track" menu
    // The menu has three lists: the main one, the colours (after "Colour") and the question
    // before removing a track that has clips on it.
    enum class TrackMenuPage { Main, Colours, ConfirmRemove };
    TrackMenuPage trackMenuPage = TrackMenuPage::Main;
    enum TrackMenuItemId : int { kAddAudio = 0, kAddMidi, kDuplicate, kRename, kColour, kRemove };
    constexpr int kColourBase = 100;   // the colour submenu returns kColourBase + the colour number


    aura::ui::SnapshotBridge bridge;
    aura::ui::UiWindow window(aura::ui::UiConfig{
        .title = "Audio Utility for Realtime Arrangement - v" AURA_VERSION_STR,
        .width = 800,
        .height = 600,
        .targetFps = static_cast<std::uint32_t>(settings.maxFps),
        .vsync = true,
    });
    aura::ui::UiRenderer renderer;

    // The same track menu as a real OS window (it may reach outside the main window). For now it
    // is a second way in, next to the in-app one: Shift + right-click on a track name. It shows the
    // same lists and its choices go through the same code below (trackMenuPage / trackChoice).
    aura::ui::PopupMenuWindow winMenu;
    bool winMenuActive = false;      // the window menu is the one showing trackMenuPage
    int winMenuPick = -1;            // set by the event hook, used once per frame
    int winMenuX = 0, winMenuY = 0;  // where it opened (screen pixels): the next list opens there too
    window.setEventHook([&](const SDL_Event& ev) {
        if (!winMenu.isOpen()) return false;
        const aura::ui::PopupMenuFrameResult r = winMenu.handleEvent(ev);
        if (r.clickedId >= 0) winMenuPick = r.clickedId;
        // While it is open it owns the keyboard and the mouse buttons.
        switch (ev.type) {
            case SDL_KEYDOWN: case SDL_KEYUP: case SDL_TEXTINPUT:
            case SDL_MOUSEBUTTONDOWN: case SDL_MOUSEBUTTONUP:
                return true;
            default:
                return false;
        }
    });

    // The window menu needs real screen positions, which only X11 gives (native Wayland has none:
    // the popup lands in the wrong place). Under Wayland, Shift + right-click opens the in-app menu.
    const char* videoDriver = SDL_GetCurrentVideoDriver();
    const bool winMenuSupported = videoDriver != nullptr && std::strcmp(videoDriver, "x11") == 0;
    std::cout << "Video driver: " << (videoDriver != nullptr ? videoDriver : "?")
              << (winMenuSupported ? "" : " (OS popup menu off)") << '\n';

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
    int activeCursorMode = 0; // 0 = default, 1 = vertical (SIZENS), 2 = horizontal (SIZEWE)

    constexpr std::uint64_t kInputHoldMs = 350u;

    aura::ui::MixerState mixerState;
    aura::ui::TimelineState timelineState;
    UndoStack undoStack;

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
    aura::ui::SidePanelState rightPanelState;
    aura::ui::PianoRollState rollState;

    // Panel layout from the last run.
    leftPanelState.customWidthPx = static_cast<float>(settings.leftWidth);
    rightPanelState.customWidthPx = static_cast<float>(settings.rightWidth);
    panelState.customHeightPx = static_cast<float>(settings.bottomHeight);
    leftPanelState.collapsed = settings.leftCollapsed;
    rightPanelState.collapsed = settings.rightCollapsed;
    panelState.collapsed = settings.bottomCollapsed;
    panelState.tab = settings.bottomTab == 1 ? aura::ui::BottomPanelState::Tab::PianoRoll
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
    }
    rollState.snapIndex = static_cast<std::uint8_t>(settings.snapIndex);
    timelineState.pxPerBeat = static_cast<float>(settings.timelineZoom);

    std::uint64_t prevFrameMs = SDL_GetTicks64();
    std::uint64_t activeHoldUntilMs = prevFrameMs + kInputHoldMs;
    int pollTimeoutMs = 0;

    aura::ui::MouseInputState initialMouse = window.mouseState();
    float prevMouseX = initialMouse.x;
    float prevMouseY = initialMouse.y;

    while (window.isValid() && window.pollEvents(pollTimeoutMs)) {
        const std::uint64_t frameStartMs = SDL_GetTicks64();
        const double rawDtSec = (frameStartMs >= prevFrameMs)
        ? static_cast<double>(frameStartMs - prevFrameMs) * 0.001
        : 0.016;
        prevFrameMs = frameStartMs;
        const float dtSec = static_cast<float>(std::clamp(rawDtSec, 0.0, 0.1));

        aura::ui::MouseInputState mouse = window.mouseState();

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

        if (anyInputEvent) activeHoldUntilMs = frameStartMs + kInputHoldMs;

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
        const aura::ui::MouseInputState rawMouse = mouse;
        const bool settingsWasOpen = settingsState.open;
        if (aura::ui::SettingsDropdown::update(settingsState, rawMouse, transportButtons.settings,
                                               std::max(1, window.drawableWidth()), settings)) {
            window.setTargetFps(static_cast<std::uint32_t>(settings.maxFps));
            if (!settings.save(settingsPath)) {
                std::cerr << "Could not save settings to " << settingsPath << '\n';
            }
        }
        const bool blockInput = settingsWasOpen || settingsState.open ||
            (settingsHoldsMouse && (rawMouse.leftDown || rawMouse.leftReleased));
        settingsHoldsMouse = blockInput && rawMouse.leftDown;
        if (blockInput) {
            mouse = aura::ui::MouseInputState{};
            mouse.x = -10000.0f;
            mouse.y = -10000.0f;
        }

        // "+ Track" menu. Same rule as the settings box: while it is open, and until the click
        // that closed it is released, nothing else sees the mouse.
        if (settingsState.open) trackMenuState.open = false;
        const bool trackMenuFull = mixer.trackCount() >= kMaxTracks;
        const bool haveSelTrack = timelineState.selTrack >= 0 &&
            static_cast<std::size_t>(timelineState.selTrack) < mixer.trackCount() &&
            !mixer.trackAt(static_cast<std::size_t>(timelineState.selTrack)).isRemoved();
        if (!haveSelTrack && trackMenuPage != TrackMenuPage::Main) trackMenuPage = TrackMenuPage::Main;

        // The colour list: a submenu of "Colour" in the in-app menu (a page of its own in the window menu).
        std::array<aura::ui::PopupMenuItem, aura::ui::kTrackColourCount> colourItems{};
        if (haveSelTrack) {
            const std::uint8_t current = mixer.trackAt(static_cast<std::size_t>(timelineState.selTrack)).colour;
            for (std::size_t k = 0; k < aura::ui::kTrackColourCount; ++k) {
                colourItems[k] = aura::ui::PopupMenuItem{
                    aura::ui::kTrackColourNames[k], true, current == k, k > 0, aura::ui::kTrackColours[k],
                    false, kColourBase + static_cast<int>(k)};
            }
        }

        // The items of one list of the menu.
        using MenuItemArray = std::array<aura::ui::PopupMenuItem, aura::ui::PopupMenu::kMaxItems>;
        const auto fillMenuItems = [&](TrackMenuPage page, MenuItemArray& menuItems, bool haveSelTrack) -> std::size_t {
        std::size_t menuCount = 0;
        if (page == TrackMenuPage::Colours) {
            const std::uint8_t current = mixer.trackAt(static_cast<std::size_t>(timelineState.selTrack)).colour;
            for (std::size_t k = 0; k < aura::ui::kTrackColourCount; ++k) {
                menuItems[k] = aura::ui::PopupMenuItem{
                    aura::ui::kTrackColourNames[k], true, current == k, k > 0, aura::ui::kTrackColours[k]};
            }
            menuCount = aura::ui::kTrackColourCount;
        } else if (page == TrackMenuPage::ConfirmRemove) {
            menuItems[0] = {"Can't be undone", false};
            menuItems[1] = {"Remove track", true};
            menuItems[2] = {"Cancel", true};
            menuCount = 3;
        } else {
            menuItems[kAddAudio] = {"Add audio track", !trackMenuFull};
            menuItems[kAddMidi] = {"Add MIDI track", !trackMenuFull};
            menuItems[kDuplicate] = {"Duplicate track", haveSelTrack && !trackMenuFull, false, false, {}, true};
            menuItems[kRename] = {"Rename", haveSelTrack};
            menuItems[kColour] = {"Colour", haveSelTrack};
            menuItems[kColour].children = colourItems;
            menuItems[kRemove] = {"Remove track", haveSelTrack, false, false, {}, true};
            menuCount = 6;
        }
        return menuCount;
        };
        MenuItemArray menuItems{};
        const std::size_t menuCount = fillMenuItems(trackMenuPage, menuItems, haveSelTrack);
        const std::span<const aura::ui::PopupMenuItem> trackMenuItems(menuItems.data(), menuCount);

        // Open the window menu on a list, at a screen position.
        const auto openWinMenu = [&](TrackMenuPage page, int sx, int sy) {
            // The right-click that opens this has just selected a track (this frame), so check again.
            const bool selNow = timelineState.selTrack >= 0 &&
                static_cast<std::size_t>(timelineState.selTrack) < mixer.trackCount() &&
                !mixer.trackAt(static_cast<std::size_t>(timelineState.selTrack)).isRemoved();
            MenuItemArray src{};
            const std::size_t n = fillMenuItems(page, src, selNow);
            std::vector<aura::ui::PopupMenuWindowItem> items;
            for (std::size_t k = 0; k < n; ++k) {
                aura::ui::PopupMenuWindowItem it;
                it.id = static_cast<int>(k);   // the item's number: what the in-app menu returns
                it.label = src[k].label;
                it.enabled = src[k].enabled;
                it.checked = src[k].checked;
                it.separatorAfter = (k + 1 < n) && src[k + 1].separatorAbove;
                items.push_back(std::move(it));
            }
            winMenuX = sx;
            winMenuY = sy;
            winMenuActive = winMenu.open(std::move(items), sx, sy, &renderer.font());
            if (winMenuActive) trackMenuPage = page;
        };
        const bool trackMenuWasOpen = trackMenuState.open;
        const bool trackMenuWasAtCursor = trackMenuState.atCursor;
        int trackChoice = aura::ui::PopupMenu::update(
            trackMenuState, mouse,
            aura::ui::TimelineWidget::addButtonRect(layout.timeline),
            trackMenuItems, window.drawableWidth(), window.drawableHeight(), renderer.font());

        // The window menu: a choice made in it is handled like one made in the in-app menu.
        const bool winMenuWasActive = winMenuActive;
        if (winMenuActive) {
            if (!trackMenuState.open && winMenuPick >= 0) trackChoice = winMenuPick;
            winMenuPick = -1;
            if (winMenu.isOpen()) winMenu.update();   // click outside closes it
        }

        // The same menu stays open, in the same place, showing another list.
        const auto showMenuPage = [&](TrackMenuPage page) {
            if (winMenuActive) {   // the window menu shows the next list in the same place
                openWinMenu(page, winMenuX, winMenuY);
                return;
            }
            trackMenuPage = page;
            trackMenuState.open = true;
            trackMenuState.atCursor = trackMenuWasAtCursor;
        };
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
                if (timelineState.selTrack == static_cast<int>(index)) {
                    timelineState.selTrack = index == 0 ? -1 : static_cast<int>(index) - 1;
                }
                if (rollTarget.track == static_cast<int>(index)) rollTarget = RollTarget{};
            }
        };

        bool removeNow = false;
        // A colour was picked: from the submenu (id kColourBase + n) or the window menu's page (n).
        const bool pickedColour = haveSelTrack && trackChoice >= 0 &&
            ((trackMenuPage == TrackMenuPage::Colours) ||
             (trackMenuPage == TrackMenuPage::Main && trackChoice >= kColourBase));
        if (pickedColour) {
            const int colourNumber = trackMenuPage == TrackMenuPage::Colours ? trackChoice : trackChoice - kColourBase;
            MixerTrack& coloured = mixer.trackAt(static_cast<std::size_t>(timelineState.selTrack));
            if (colourNumber < static_cast<int>(aura::ui::kTrackColourCount) &&
                coloured.colour != static_cast<std::uint8_t>(colourNumber)) {
                undoStack.execute(std::make_unique<SetTrackColourCommand>(
                    coloured, coloured.colour, static_cast<std::uint8_t>(colourNumber)));
            }
            trackMenuPage = TrackMenuPage::Main;
        } else if (trackMenuPage == TrackMenuPage::ConfirmRemove && trackChoice >= 0) {
            removeNow = (trackChoice == 1);
            trackMenuPage = TrackMenuPage::Main;
        } else if (trackMenuPage == TrackMenuPage::Main && trackChoice == kRename && haveSelTrack) {
            timelineState.renameRequest = timelineState.selTrack;
        } else if (trackMenuPage == TrackMenuPage::Main && trackChoice == kColour && haveSelTrack) {
            showMenuPage(TrackMenuPage::Colours);
        } else if (trackMenuPage == TrackMenuPage::Main && trackChoice == kRemove && haveSelTrack) {
            // An empty track goes at once. One with clips on it asks first, because removing a
            // track also clears the undo history.
            const MixerTrack& t = mixer.trackAt(static_cast<std::size_t>(timelineState.selTrack));
            const bool hasClips = t.isMidi() ? !t.midi->instances().empty() : !t.track->clips().empty();
            if (hasClips) showMenuPage(TrackMenuPage::ConfirmRemove);
            else removeNow = true;
        } else if (trackMenuPage == TrackMenuPage::Main && trackChoice == kDuplicate &&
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
            }
        } else if (trackMenuPage == TrackMenuPage::Main && !trackMenuFull &&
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
            }
        }

        if (removeNow && haveSelTrack) {
            // Removing only flags the track. Its memory is freed when the audio thread is stopped,
            // so: flag it, stop the engine (that frees it and closes the gap), start it again.
            const std::size_t idx = static_cast<std::size_t>(timelineState.selTrack);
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
        }
        if (winMenuActive && !winMenu.isOpen()) winMenuActive = false;   // picked, cancelled or clicked away
        if (!trackMenuState.open && !winMenuActive) trackMenuPage = TrackMenuPage::Main;
        const bool menuBlocks = trackMenuWasOpen || trackMenuState.open || winMenuActive || winMenuWasActive ||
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
            if (panelState.isFloating(t)) tabFrame[i] = aura::ui::BottomPanel::floatingRect(panelState, t, viewW, viewH);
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
            if (panelState.isFloating(t) && panelState.floater(t).drag != aura::ui::BottomPanelState::FloatDrag::None) {
                bottomOwns = true;
                ownerTab = t;
            }
        }
        if (!bottomOwns && !(rightPanelState.floating && rightPanelState.floatDrag != aura::ui::SidePanelState::FloatDrag::None) &&
            !(leftPanelState.floating && leftPanelState.floatDrag != aura::ui::SidePanelState::FloatDrag::None)) {
            const BTab frontToBack[2] = {panelState.floatTop, panelState.backTab()};
            for (const BTab t : frontToBack) {   // the mouse over a floating tab: the one in front wins
                if (panelState.isFloating(t) &&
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
            if (aura::ui::pointInRect(transportButtons.play, mouse.x, mouse.y)) {
                transport.play();
            } else if (aura::ui::pointInRect(transportButtons.pause, mouse.x, mouse.y)) {
                transport.pause();
            } else if (aura::ui::pointInRect(transportButtons.stop, mouse.x, mouse.y)) {
                transport.stop();
            } else if (aura::ui::pointInRect(transportButtons.metronome, mouse.x, mouse.y)) {
                metronome.setEnabled(!metronome.isEnabled());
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

        // Renaming a track: the text box owns the keyboard, so shortcuts (Delete, S, Ctrl+Z ...) are
        // switched off while it is open.
        if (timelineState.renameTrack >= 0) {
            mouse.deletePressed = mouse.splitPressed = mouse.duplicatePressed = false;
            mouse.copyPressed = mouse.cutPressed = mouse.pastePressed = false;
            mouse.selectAllPressed = mouse.deselectPressed = false;
            mouse.undoPressed = mouse.redoPressed = false;
            mouse.toggleLeftPressed = mouse.toggleBottomPressed = mouse.toggleRightPressed = false;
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
        if (timelineState.undoRequested) {
            if (undoStack.undo()) timelineState.selClip = -1;
            timelineState.undoRequested = false;
        }
        if (timelineState.redoRequested) {
            if (undoStack.redo()) timelineState.selClip = -1;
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
                if (keep && timelineState.renameTrack >= 0 &&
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
                window.setTextInput(false);
            };

            if (timelineState.renameRequest >= 0) {
                const auto ti = static_cast<std::size_t>(timelineState.renameRequest);
                if (timelineState.renameTrack >= 0) endRename(true);
                if (ti < mixer.trackCount() && !mixer.trackAt(ti).isRemoved()) {
                    timelineState.renameTrack = timelineState.renameRequest;
                    timelineState.renameText = mixer.trackAt(ti).track->name();
                    aura::ui::textedit::selectAll(timelineState.renameText, timelineState.renameCursor,
                                                  timelineState.renameAnchor);   // typing replaces the old name
                    timelineState.renameDragging = false;
                    timelineState.renameCommit = false;
                    window.setTextInput(true);
                }
                timelineState.renameRequest = -1;
            } else if (timelineState.renameTrack >= 0) {
                const bool gone = static_cast<std::size_t>(timelineState.renameTrack) >= mixer.trackCount() ||
                                  mixer.trackAt(static_cast<std::size_t>(timelineState.renameTrack)).isRemoved();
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
                    if (!timelineState.renameStops.empty()) {
                        if (rawMouse.leftPressed && inBox) {
                            cur = stopAt(rawMouse.x);
                            if (rawMouse.leftDoubleClicked) te::selectAll(txt, cur, anc);
                            else if (!extend) anc = cur;
                            timelineState.renameDragging = !rawMouse.leftDoubleClicked;
                        } else if (timelineState.renameDragging && rawMouse.leftDown) {
                            cur = stopAt(rawMouse.x);
                        }
                    }
                    if (!rawMouse.leftDown) timelineState.renameDragging = false;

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

        // A right-click on a track name opens the track menu at the mouse.
        if (timelineState.menuTrack >= 0) {
            if (!settingsState.open) {
                if (rawMouse.shiftHeld && winMenuSupported) {   // Shift + right-click: the menu as an OS window
                    int gx = 0, gy = 0;
                    SDL_GetGlobalMouseState(&gx, &gy);
                    trackMenuState.open = false;
                    openWinMenu(TrackMenuPage::Main, gx, gy);
                } else {
                    aura::ui::PopupMenu::openAt(trackMenuState, timelineState.menuX, timelineState.menuY);
                }
            }
            timelineState.menuTrack = -1;
        }

        if (leftPanelState.floating) {
            SidePanel::updateFloating(leftPanelState, SidePanel::Side::Left,
                                      floatOwner == FloatOwner::Left ? floatMouse : mouse, viewW, viewH);
        } else {
            SidePanel::update(
                leftPanelState, mouse, layout.leftPanel, layout.leftResizeHandle,
                layout.leftPanelMinW, layout.leftPanelMaxW);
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
            if (!panelState.isFloating(t)) continue;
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
        if (!panelState.resizing && !leftPanelState.resizing && !rightPanelState.resizing && !floatDragging) {
            aura::ui::AppSettings now = settings;
            now.leftWidth = static_cast<int>(std::lround(leftPanelState.customWidthPx));
            now.rightWidth = static_cast<int>(std::lround(rightPanelState.customWidthPx));
            now.bottomHeight = static_cast<int>(std::lround(panelState.customHeightPx));
            now.leftCollapsed = leftPanelState.collapsed;
            now.rightCollapsed = rightPanelState.collapsed;
            now.bottomCollapsed = panelState.collapsed;
            now.bottomTab = panelState.tab == aura::ui::BottomPanelState::Tab::PianoRoll ? 1 : 0;
            now.snapIndex = std::min<int>(rollState.snapIndex, 2);
            now.timelineZoom = static_cast<int>(std::lround(timelineState.pxPerBeat));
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
                    now.floats[AS::kFloatMixer + i] = place(fl.floating, fl.rect);
                }
                now.floats[AS::kFloatLeft] = place(leftPanelState.floating, leftPanelState.floatRect);
                now.floats[AS::kFloatRight] = place(rightPanelState.floating, rightPanelState.floatRect);
            }
            if (!(now == settings)) {
                settings = now;
                if (!settings.save(settingsPath))
                    std::cerr << "Could not save settings to " << settingsPath << '\n';
            }
        }

        // What a bottom tab does with the mouse and keys, in its `content` area.
        const auto updateTabContent = [&](BTab tab, aura::ui::RectPx content,
                                          const aura::ui::MouseInputState& tabIn) {
            if (content.w <= 0.0f || content.h <= 0.0f) return;
            if (tab == BTab::PianoRoll) {
                if (rollPattern == nullptr) return;
                const std::size_t notesBefore = rollPattern->notes().size();
                const bool draggingBefore = (rollState.drag != aura::ui::PianoRollState::Drag::None);
                if (rollFocusPending) {
                    aura::ui::PianoRollWidget::focusOnClip(rollState, content, *rollPattern, rollInstance);
                    rollFocusPending = false;
                }
                aura::ui::PianoRollWidget::update(rollState, tabIn, dtSec, content, *rollPattern);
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
        for (int i = 0; i < aura::ui::BottomPanelState::kTabCount; ++i) {
            const BTab t = aura::ui::BottomPanelState::tabAt(i);
            if (!panelState.isFloating(t)) continue;   // (just docked this frame: from the next frame)
            const aura::ui::RectPx frame = aura::ui::BottomPanel::floatingRect(panelState, t, window.drawableWidth(), window.drawableHeight());
            updateTabContent(t, aura::ui::BottomPanel::floatingBodyRect(aura::ui::BottomPanel::floatingInnerRect(frame), t), tabMouse[i]);
        }
        if (!panelState.allFloating() && layout.mixerVisible && !panelState.collapsed) {
            updateTabContent(panelState.tab, aura::ui::BottomPanel::contentRect(layout.mixer, false), mouse);
        }

        mouse.scrubbingTimeline = (timelineState.drag == aura::ui::TimelineState::Drag::Ruler);

        const float decayFactor = std::pow(0.02f, dtSec);
        for (std::size_t i = 0; i < mixer.trackCount(); ++i) {
            mixer.trackAt(i).meter.decay(decayFactor);
        }

        aura::ui::UiSnapshot snap{};
        populateSnapshot(snap, engine, mixer);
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

        renderer.render(window, snapshot, metronome.isEnabled(), rawMouse, &timelineState, &mixer,
                        &mixerState, &panelState, &rollState, rollPattern, rollPattern != nullptr ? &rollInstance : nullptr,
                        &leftPanelState, &rightPanelState, &settings, settingsState.open, &patternStore,
                        &trackMenuState, trackMenuItems);
        window.endFrame();
        if (winMenu.isOpen()) winMenu.render();   // its own window; the main context is current again after

        const bool overVertHandle =
            (layout.resizeHandle.w > 0.0f) &&
            (layout.resizeHandle.h > 0.0f) &&
            aura::ui::pointInRect(layout.resizeHandle, mouse.x, mouse.y);
        const bool overHorizHandle =
            ((layout.leftResizeHandle.w > 0.0f && layout.leftResizeHandle.h > 0.0f &&
            aura::ui::pointInRect(layout.leftResizeHandle, mouse.x, mouse.y)) ||
            (layout.rightResizeHandle.w > 0.0f && layout.rightResizeHandle.h > 0.0f &&
            aura::ui::pointInRect(layout.rightResizeHandle, mouse.x, mouse.y)));

        const int desiredCursorMode =
            (panelState.resizing || overVertHandle) ? 1 :
            ((leftPanelState.resizing || rightPanelState.resizing || overHorizHandle ||
              (timelineState.trimCursor && !trackMenuState.open && !settingsState.open)) ? 2 : 0);

        if (desiredCursorMode != activeCursorMode) {
            if (desiredCursorMode == 1 && resizeCursor != nullptr) {
                SDL_SetCursor(resizeCursor);
            } else if (desiredCursorMode == 2 && resizeHorizCursor != nullptr) {
                SDL_SetCursor(resizeHorizCursor);
            } else if (defaultCursor != nullptr) {
                SDL_SetCursor(defaultCursor);
            }
            activeCursorMode = desiredCursorMode;
        }

        const std::uint64_t nowAfterRenderMs = SDL_GetTicks64();
        const bool keepHighFps =
        transport.isPlaying() ||
        winMenu.isOpen() ||
        anyDragActive ||
        anyMeterActive ||
        (nowAfterRenderMs <= activeHoldUntilMs);

        pollTimeoutMs = keepHighFps ? 0 : settings.idleWaitMs;

        window.paceFrame(frameStartMs);

        prevMouseX = rawMouse.x;
        prevMouseY = rawMouse.y;
    }

    engine.stop();
    engine.setMixer(nullptr);
    engine.setTransport(nullptr);

    if (activeCursorMode != 0 && defaultCursor != nullptr) SDL_SetCursor(defaultCursor);
    if (resizeHorizCursor != nullptr) SDL_FreeCursor(resizeHorizCursor);
    if (resizeCursor != nullptr) SDL_FreeCursor(resizeCursor);

    return 0;
}

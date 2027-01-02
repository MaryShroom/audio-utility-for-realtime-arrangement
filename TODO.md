# AURA — Audio Utility for Realtime Arrangement
> **Target Platform:** Linux (Ubuntu 24.04+) | **Language:** C++20 | **Build System:** CMake + Ninja | **Audio Backend:** ALSA

---

## Phase 1: Audio Output & Basic Synthesis (Simple)
*Goal: Get clean, reliable sound out of your speakers without files, timelines, or plugins.*

- [x] **Project & Build Setup**
  - [x] Configure `CMakeLists.txt` with C++20, Ninja generator, and `ALSA::ALSA`
  - [x] Separate headers (`include/`) and implementation files (`src/`)
  - [x] Track vendored dependency licenses under `third_party/licenses/` (including `stb_truetype.LICENSE` for `stb_truetype.h`)
- [x] **Audio Backend Connection**
  - [x] Wrap ALSA PCM output stream in an RAII class (`AlsaOutput`)
  - [x] Handle ALSA buffer underruns (`-EPIPE`) gracefully
- [x] **Sample Rate & Buffer Loop / Callback**
  - [x] Configure sample rate (`48000` Hz), stereo channels, and frame-based period buffers
  - [x] Refactor blocking write loop into a dedicated audio engine thread / callback abstraction
- [x] **Basic Oscillators** (now the waveforms inside `PolySynth`: sine, saw, square, triangle; the separate `Oscillator` class was unused and was removed)
- [x] **Master Gain & Clipping Protection**
  - [x] Clamp sample output to `[-1.0f, 1.0f]`
  - [x] Add a dedicated master gain / limiter stage before writing to ALSA
  - [x] Add muted/unmuted

---

## Phase 2: Audio Files, Transport & Basic Mixing
*Goal: Build the foundation of a multitrack audio player and mixer.*

- [x] **WAV / Audio File Loading**
  - [x] Integrate `libsndfile` or `dr_wav` into CMake
  - [x] Create an `AudioBuffer` / `AudioClipData` class to hold decoded PCM float samples and sample rate metadata
- [x] **Transport Controls**
  - [x] Implement `Transport` state machine (`Stopped`, `Playing`, `Paused`)
  - [x] Track playhead position accurately in samples (with helper conversions to/from seconds)
  - [x] Enforce sample-rate matching / warning on clip load (pragmatic Phase 2 start; defer offline resampling or fractional phase stepping to a later setting/enhancement)
  - [x] Thread-safe position updates (seek/stop/advance use a versioned atomic, no ABA race)
- [x] **Tracks & Clip Placement**
  - [x] Create `AudioClip` struct (buffer reference, timeline start position in samples, clip offset, length)
  - [x] Create `AudioTrack` class capable of scheduling and reading overlapping/sequential clips at the current playhead
  - [x] Apply deterministic channel mapping rules when reading clips into track/stereo buffers (e.g., mono duplicated to L/R, stereo mapped 1:1, extra channels safely clamped/folded down, zero heap allocations on the audio thread)
- [x] **Mixer Bus & Pan**
  - [x] Sum active tracks into a stereo master bus
  - [x] Add per-track volume gain, mute/solo flags, and constant-power stereo panning
- [x] **Basic Real-Time Effects**
  - [x] Define an `AudioEffect` interface (`process(std::span<float> left, std::span<float> right)`)
  - [x] Implement a one-pole low-pass/high-pass filter
  - [x] Implement a simple stereo delay/echo effect
  - [x] Add peak level metering per track and on the master bus

---

## Phase 3: MIDI, Sequencing & Virtual Instruments
*Goal: Transition from static audio playback to musical sequencing and software synthesis.*

- [x] **MIDI Input & Parsing**
  - [x] Open ALSA Sequencer (`snd_seq_*`) or integrate `RtMidi` for hardware/virtual MIDI input
  - [x] Parse Note On, Note Off, and Control Change (CC) messages into lightweight structs
- [x] **Tempo, Beats & Time Signature**
  - [x] Add BPM and time signature (e.g., `4/4`) to `Transport`
  - [x] Implement conversions between musical time (bars, beats, PPQ ticks) and sample positions ($\text{samples\_per\_beat} = \frac{\text{sample\_rate} \times 60.0}{\text{bpm}}$)
- [x] **Piano Roll / Step Data Model**
  - [x] Represent MIDI notes (`pitch`, `velocity`, `startBeat`, `durationBeats`) inside a `MidiClip`
  - [x] Schedule MIDI events accurately within each audio processing block
- [x] **Polyphonic Synthesizer**
  - [x] Convert MIDI note numbers to frequencies ($f = 440 \times 2^{(n - 69) / 12}$)
  - [x] Implement an `AdsrEnvelope` generator (Attack, Decay, Sustain, Release)
  - [x] Build a `PolySynth` voice manager supporting multiple simultaneous notes and voice stealing
- [x] **Metronome / Click Track**
  - [x] Generate accented downbeat and regular beat clicks synced to `Transport` BPM

---

## Phase 4: Recording, Editing & Arrangement
*Goal: Turn the playback engine into an interactive production and recording workspace.*

- [x] **Audio Input Recording**
  - [x] Open ALSA PCM capture stream (`SND_PCM_STREAM_CAPTURE`)
  - [x] Use a lock-free Single-Producer Single-Consumer (SPSC) ring buffer to pass recorded samples from the audio thread to a disk-writer `std::jthread`
  - [x] Save recorded audio directly to WAV files without blocking real-time playback
- [x] **Non-Destructive Clip Editing**
  - [x] Support trimming clip start/end points without modifying underlying audio buffers
  - [x] Support splitting clips at a playhead position and duplicating regions
  - [x] Apply short linear/cosine fade-ins and fade-outs at clip boundaries to prevent clicks
- [x] **Automation Lanes**
  - [x] Store timestamped automation breakpoints for parameters (volume, pan, filter cutoff)
  - [x] Interpolate parameter values smoothly per block or per sample during playback
- [x] **Project Save / Load**
  - [x] Serialize project metadata, tracks, clips, MIDI patterns, tempo, and automation to disk (e.g., JSON via `nlohmann/json`)
  - [x] Restore full session state and reload referenced audio files cleanly

---

## Phase 5: Plugin Hosting, UI & Full DAW Features (Full-Fledged)
*Goal: Scale AURA into a complete digital audio workstation.*

- [x] **Plugin Hosting (LV2 / CLAP / VST3)**
  - [x] Choose primary Linux plugin standard (CLAP `1.2.11` headers vendored; `ClapLibrary` & `ClapPluginInstance` implemented and verified under ASan/TSan)
  - [x] Dynamically load external instruments and effects into mixer tracks/buses and pass audio/MIDI buffers and parameter updates per block
- [x] **Graphical User Interface**
  - [x] Set up SDL2 + OpenGL 3.3 Core window (`UiWindow`), `UiRenderer`, lock-free `SnapshotBridge` double-buffering, and `TransportIndicator` (verified under ASan/TSan)
  - [x] Extract shared `QuadBatch` primitive batcher (`VAO` / `VBO` / `#version 330 core` shader) to keep per-frame UI drawing allocation-free and batched
  - [x] Implement pixel-to-NDC layout helper (`RectPx` -> NDC) and enforce minimum window bounds (`SDL_SetWindowMinimumSize`) with safe rect clamping
  - [x] Define main DAW window layout (top transport bar, flexible center timeline/arrangement workspace, and docked mixer/meter strip) with compact/collapse rules and `glScissor` clipping for scrollable/container panels
  - [x] Implement `FontAtlas` (`stb_truetype.h` `GL_RED` atlas + metrics/quad layout helpers) and wire `src/ui/FontAtlas.cpp` into `CMakeLists.txt`
  - [x] Port `MixerWidget` to light-paper track/master strips with dual vertical peak meters, faders, pan indicators, `M`/`S` toggles, and `FontAtlas` labels (track names, `MASTER`, `M`, `S`) synced via `UiSnapshot` (`gain`, `pan`, `masterGain`, `name`) under ASan/TSan
  - [x] Add interactive mouse hit-testing and dragging in `MixerWidget` (`MixerState` + `MixerWidget::update`) for track faders, pan dials, M/S toggles, and master fader, plus multi-track test setup in `UiMain.cpp` (verified under ASan/TSan, including intentional long-name header clipping check)
  - [x] Render timeline arrangement view, audio waveforms, mixer faders, and per-track peak meters
  - [x] Piano roll editor in a MIXER / PIANO ROLL bottom-panel tab (draw/move/resize/delete notes, velocity lane, scroll + ctrl-wheel zoom, 1/4 1/8 1/16 snap) on top of `MidiClip` (editor only, UI thread)
  - [x] Timeline scrolling (wheel, shift-wheel, both scrollbars), ruler scrubbing, and mixer horizontal scroll
- [x] **Aux / Send Buses & Routing**
  - [x] Support pre/post-fader sends from tracks to shared return buses (reverb/delay) and submix groups
- [x] **Offline Rendering (Export / Bounce)**
  - [x] Run the audio graph faster than real time (disconnected from ALSA hardware timing) to render mixes directly to WAV/FLAC
- [x] **Undo / Redo & Latency Compensation**
  - [x] Implement Command pattern history stack for non-destructive edits
  - [x] Measure plugin/effect processing latency and align tracks automatically (Plugin Delay Compensation). Tried and working with LSP Graphic Equalizer x32 (linear phase, 4096 samples): see the steps below
    - [x] 1. `AudioEffect::latencySamples()` (0 for the built-in effects, the reported value for a CLAP plugin). Tried and working (LSP Graphic Equalizer x32, linear phase, 4096 samples)
    - [x] 2. The latency of each track and bus chain is added up (`FxChain::latencySamples()`, `Mixer::trackLatencySamples` / `busLatencySamples`) whenever the chain changes: add, remove, reorder, clear, copy, project open. A bypassed effect still counts, so toggling it does not shift the timing. Tried and working (LSP Graphic Equalizer x32, linear phase, 4096 samples)
    - [x] 3. Mixer: every track is held back to the slowest track chain (after its effects, before sends and fader), every bus to the slowest bus chain, and the direct track sum waits for the slowest bus, so direct, send and bus paths land together (`Mixer::totalLatencySamples()` = slowest track + slowest bus). Delay lines are sized once (0.75 s at the sample rate, longer is clamped) and the amounts are worked out each block, so nothing is allocated on the audio thread. A muted or silent track forgets its delay line. Only effect chains count, not a hosted plugin attached with `setClapPlugin` (nothing attaches one yet). The whole mix comes out that many samples late against the playhead (the click is held back to match). Tried and working (LSP Graphic Equalizer x32, linear phase, 4096 samples)
    - [x] 4. A sidechain effect gets its source held back to line up with the sound it works on (the source is tapped after its fader and pan but before its delay compensation; the effect delays it by the latency of the chain before it, minus the source's own; a bus effect counts the slowest track as well). A source that is later than the effect's input cannot be brought forward, so it stays late by the difference. The offline render drops the first `totalLatencySamples()` frames and holds the synth and click back the same amount, so the file starts at song time 0 and keeps its length; the live click is held back too. Tried and working (LSP Graphic Equalizer x32, linear phase, 4096 samples)
    - [x] 5. The host now offers the CLAP latency extension: when a plugin says `latency.changed` (or asks for a restart), the UI loop re-reads every effect's latency and adds the chains up again (`Mixer::updateAllLatencies`), and the audio thread uses the new numbers from the next block. A plugin is not deactivated and reactivated on `request_restart`, so one that only changes its latency after a restart keeps the old value until the project is reopened. The bottom FX tab shows the picked effect's latency in samples and ms, and the whole chain's when it differs (nothing is shown at 0). Changing the latency while playing may click once (the delay lines restart). Tried and working (LSP Graphic Equalizer x32, linear phase, 4096 samples)

---

## Features
*Planned and upcoming feature expansions beyond core Phase 5 milestones.*

- [ ] **Additional Plugin Formats** *(after core DAW & UI workflow is working)*
  - [ ] Add LV2 plugin hosting support
  - [ ] Add VST3 plugin hosting support
- [ ] **Timeline track controls (corner under track list)**
  - [x] Add `+ Track` button and menu (Add audio track, Add MIDI track, Remove selected, Duplicate, Rename, Colour); right-click on a track name opens the same menu
    - [x] `- Track` button beside `+ Track` (empty track goes at once, one with clips asks first in a menu under the button; no flash of the main menu). `+ Track` opens as its own window when menus are set to own window
    - [x] Per-track fold arrow: lane folds to a 26 px strip (clips draw as plain bars), saved as `collapsed` in the project; lane heights go through `laneHeight` / `laneOffset` / `laneAt` in `TimelineWidget.cpp`. Checked in the app
    - [x] Collapse all / Expand all: in the track menu (right-click a track name, or "+ Track") and in the region menu (right-click the ruler or empty lane space). Tried and working. A view setting, no undo (like the fold arrow)
    - [x] Drag the bottom edge of a track name box to resize its lane (50 to 300 px, up-down cursor on the edge, double-click = default height; folded lanes keep their height for later). Saved as `laneHeight` in the project (optional, old files open at the default). Tried and working, also after save and reopen. Not yet: resize all tracks at once, a lane height for the piano roll / automation
  - [x] Horizontal zoom slider above `+ Track` (log scale, double-click resets; keyboard and wheel zoom work too)
- [ ] **Loop region**
  - [x] Drag in the ruler or on empty lane space to select a range; right-click there: Add loop / Loop on / Remove loop / Clear selection; LOOP button; drag the loop ends in the ruler
  - [x] `Transport::advanceSegments`: sample-accurate wrap in the audio callback (offline export ignores the loop)
  - [ ] Check by ear on a real device (no click at the wrap yet: no crossfade), keep the loop in the project file, undo for loop edits, auto-scroll while dragging a range
- [ ] **Patterns and MIDI tracks**
  - [x] Split `MidiClip` into `MidiPattern` (notes) and clip instances (track, start, length, offset)
  - [x] MIDI track type (`MidiTrack`, `MidiPatternStore`), played through individual `PolySynth` (see "Per-track synths")
  - [x] MIDI clips on the timeline: drawn with a note preview, select, move, trim, split (`S`), duplicate (`Ctrl+D`), delete, undo / redo
  - [x] Double-click a MIDI clip opens the piano roll on that clip's pattern (replaces the demo pattern)
  - [x] CLIPS tab (section 3): pattern and audio cards, + new pattern, drag onto lanes, rename, duplicate, delete, linked marker. All checked in the app.
  - [x] Short clips can be trimmed (grab zone is at most a third of the clip; clips under 9 px only move)
  - [x] Move a MIDI clip to another MIDI track by dragging (over an audio lane it stays on the last MIDI track; one undo step, "Move MIDI Clip To Track")
  - [ ] CLIPS: delete a pattern together with its clips, or free its slot; undo for rename, new and duplicate; copy, paste and mouse placement in the rename box
  - [ ] CLIPS: remove or relink audio files from the AUDIO CLIPS list
  - [x] PLUGINS tab: lists the scanned CLAP effects with a Rescan button (see the CLAP in the FX chain item). Tried and working, Rescan too
- [ ] **Per-track synths (MIDI tracks with their own instrument)**
  - [x] Give each MIDI track its own `PolySynth`, created only for MIDI tracks, instead of the one shared `pianoSynth` in `UiMain` (replaces the shared-synth step above)
  - [x] Render each track's synth into that track's buffer inside `Mixer`, so fader, pan, mute, solo and meter work on MIDI tracks
  - [ ] Per-track effect slots: built-in effects done (see the FX chain item); CLAP instruments / effects on a track still to do
  - [x] Separate voices per track: no voice stealing, and a NoteOff on one track can't cut a note on another
  - [x] Per-track synth settings (waveform, ADSR) stored with the track and in the project file; TRACK tab of a MIDI track, undo, save/open and duplicate tried and working
  - [x] Release a track's own notes on stop or mute without touching other tracks
- [ ] **MIDI effects (notes in, notes out, before the track's synth)**
  - [ ] Design the hook first: an effect gets the block's events (sorted by `sampleOffset`) and writes its own, on the audio thread with no allocation and no locks (the old `MidiEffect.hpp` sketch is in git history: `prepare`, `reset`, `process(in, out)`, output sorted with NoteOff first at equal offsets). Decide where it runs in `MidiTrack::renderBlock`: clip events and live notes both go through it
  - [ ] A chain of MIDI effects per MIDI track (a slot list like the FX chain), saved in the project, undo, Duplicate track copies it, a small panel or the FX tab to edit it
  - [ ] Transpose (semitones), the simplest one: a good first effect to prove the hook
  - [ ] Chord (one note in, a chord out: pick from a list or set the intervals)
  - [ ] Arpeggiator (rate, direction up / down / up-down / random, octaves, gate; it steps a held chord with no new input, and needs the transport for its rate; a note-off must always come, also when the track is muted or the song stops)
  - [ ] Other ideas, later: velocity scale or curve, note length, note filter by range, humanize, scale lock, MIDI delay
  - [ ] Automation lanes for their knobs (a new `AutomationTarget` kind, see the "new automatable control" steps in `AGENTS.md`)
- [ ] **Pattern store limits**
  - [x] Replace the per-pattern 3 x 4096-note reserve in `MidiPatternBridge` (384 KB each) with snapshots sized to the pattern's real note count, built on the UI thread and swapped in the way `MidiTrack` swaps its clip list
  - [x] Raise `kMaxPatterns` (256 or 999, as in FL Studio) once memory per pattern follows its note count; the store itself is only an array of pointers
  - [ ] 4096-note cap is `kMaxSnapshotNotes`, enforced by the piano roll; the truncation in the bridge is only a backstop. Decide whether to lift the cap.
  - [x] Patterns can now be created from the UI (CLIPS tab "+ new pattern" and Duplicate, double-click on an empty MIDI lane)
- [ ] **Notification popup (toast)**
  - [x] App-wide toasts (`ToastState` / `ToastWidget`): levels info / warning / error, errors stay until clicked and the click is used up, wrapped text kept inside the window; Save / Open / drop / track errors / "could not save settings" use them
  - [x] Checked in the app: Save, a 44.1 kHz WAV drop (error), a 70 MB WAV loading without freezing the UI
  - [x] Tried: Open with unsaved changes
  - [ ] Not tried: the other toast levels
  - [ ] Wrap long text (`wrapText`), keep it inside the window at any size, never block clicks on what is under it
- [ ] **Icons (`IconAtlas`)**
  - [x] FloatOut / DockIn come from the atlas; `IconAtlas::drawInSlot` is the one place that centres an icon on whole pixels
  - [x] Loop icon redrawn on the 16 px grid with 2 px strokes (the first one was grey and uneven)
  - [ ] Record icon on the track record-arm dot (`drawRecordDot`, applied, not yet looked at in the app) and a transport record button
  - [x] One rule: simple geometric icons (play / pause / stop / metronome / settings / panel toggles / chevrons) stay in `Icons.cpp`; anything with detail goes in the atlas. The unused atlas Play / Stop / Pause / Metronome are deleted
  - [x] Seen in the real app, they look fine: Folder, FolderOpen, Wav, Aura (project file), TriRight / TriDown, Close, Plus, Save, Delete, PopOut (two windows, replaces the `FloatOut` copy)
  - [ ] Browser rows use them: triangle + folder / wav / .aura icon (`IconAtlas::drawInSlot` with a clip rect, so a half-scrolled row does not draw over the tabs); LOOP button shows the Loop icon (button widened 48 -> 68 px)
  - [ ] Draw Close / Plus / Save / Delete where they belong (`+ Track`, panel close, save button, delete track / clip); they are baked but unused
  - [ ] Maybe: a Metronome with a pendulum in the atlas, only if the `Icons.cpp` one stops being enough
  - [ ] Bake at the UI scale (the atlas is built once at 16 px)
- [x] **Theme**
  - [x] Runtime theme: `theme::kInk` / `kPaper` / ... are set by `theme::setTheme()`; scrollbar, roll row, header, bar, clear and track colours are theme roles (no more local colour copies)
  - [x] Paper / Dark / Blueprint: Theme row in the settings dropdown and a theme button left of the gear (one click = next theme); saved as `theme=` in `settings.conf`
  - [x] Look through Dark and Blueprint in the real app: text on track colours, selected / hover states, the accent colour, icons, roll grid, mixer, toasts
  - [x] Move the layout numbers (`kTopBarH`, `kLaneH`, ...) from `AuraTheme.hpp` next to the widgets that use them
  - [ ] Maybe: a user theme from a `.json` file (later)
- [x] **Transport bar: Undo / Redo buttons**
  - [x] Two arrow buttons left of the theme button (grey when there is nothing to undo / redo); same as Ctrl+Z / Ctrl+Shift+Z. They hide below about 720 px of bar width (the keys still work)

- [ ] **Timeline title-row toolbar**
  - [x] Snap selector (a dropdown under the button: OFF / BAR / 1/4 / 1/8 / 1/16), FOLLOW playhead toggle, px/beat readout; hides right-to-left when narrow; saved in settings
  - [x] Marker strip (placeholder, above the ruler) and loop strip (below the ruler) with small gaps; loop edges are 1 px lines, the playhead is an orange 1 px line
  - [ ] Markers / flags themselves (the strip only reserves the space)
  - [ ] Snap step follows zoom level
- [ ] **Browser panel (left side panel)**
  - [x] FILES tab: lists the folder the app was started in (folders first, then `.wav`), expand / collapse, wheel scroll, auto rescan
  - [x] Drag a `.wav` onto an audio lane to add an undoable clip (refuses MIDI lanes, other sample rates, files over 256 MB)
  - [ ] Scrollbar dragging
  - [x] CLIPS tab: pattern and audio cards, + new pattern, drag onto lanes, rename / duplicate / delete (see Patterns and MIDI tracks)
  - [x] PLUGINS tab: lists the scanned CLAP effects (tried and working; the Rescan button is on the line above)
  - [x] Inspector (right panel, follows the selected track and clip). Tried and working: TRACK (name by double-click, colour swatches, volume and pan sliders with double-click reset, M / S) and CLIP (MIDI: pattern name, bars, used xK, Make unique, Duplicate; audio: file name, start / length / fade in / fade out in seconds, each edit one undo step). The panel scrolls with the mouse wheel (smooth, like the timeline) when it is taller than the window; the TRACK / SENDS / CLIP sections are tabs (see the tabs item below); docked side panels are at least 160 px wide
  - [ ] Undo / redo keep the selected clip when it is still in the list (built, not yet tried; used to deselect). After an undo that adds or removes clips the selection can land on a neighbour clip: give clips an id if that bothers
  - [x] Browser lists scroll smoothly with the wheel (tried and working)
  - [ ] PLUGINS tab (browser): scroll bar (wheel only, like the FILES list) under the Rescan row. Built, not yet tried
  - [ ] SENDS: the "+ Bus" button shows how many buses there are, "+ Bus 5/16" (just "+ Bus 5" when the panel is too narrow). Built, not yet tried
  - [ ] SENDS: rename a bus from the inspector (a double-click on the Bus button only steps to the next bus; renaming works in the mixer strip)
  - [x] Inspector SENDS (the middle tab): the send slots of the selected track (4 to start, "+ Send" adds more, up to 16), each with an on / off button, a Bus button (cycles through the buses in use), Pre / Post fader and a level slider (double-click = 0). Every change is one undo step. Tried and working: + Send, the Bus button, Pre / Post, the level slider, undo / redo, save and reopen. A return bus has no strip or plugin UI yet, so a send into a bus with no plugin only adds the track again
  - [x] More return buses: 4 to start, "+ Bus" in the SENDS section adds one, up to 16 (tried and working; one undo step; the project file keeps the bus and slot counts, a send to a bus the file lacks opens switched off). More than 16 would need a bigger array (FL Studio users may want it)
  - [ ] Remove a return bus / a send slot (needs care: sends point at buses by number, and a bus can hold a plugin)
  - [x] Return bus strips in the mixer, after the track strips (a double line between them): name, meters, fader, pan, mute (no solo, dark band under the name). Double-click the name to rename it (one undo step; empty or blank keeps the old name). Names are saved in the project (`"name"` in `returnBuses`, old files open as "Bus N") and shown on the inspector's Bus buttons. Tried and working (also in the detached mixer window)
  - [ ] Return bus effects: the FX tab can target a return bus (see the FX chain item), so sends have something to do. Bus fader / pan / mute changes are undoable (see Undo for volume, pan, mute and solo)
  - [x] Inspector: clip gain for audio clips. Tried and working: a Gain slider in CLIP (dB, silence to +12 dB, snaps to 0 dB, double-click = 0 dB; one undo step per drag), `AudioClip::gain` applied by the audio thread (and the offline render), saved in the project as an optional `gain` (a file without it plays at 1). Duplicate and split keep it
  - [x] The timeline draws a clip's waveform scaled by its gain (a clip louder than full scale draws full height). Tried and working
  - [x] Clip gain: right-click (or Ctrl+click) the Gain slider and type a dB value, Enter to apply (one undo step, Esc cancels, below -60 or `-inf` = silence, above +12 = +12). Tried and working: a value above +12 is capped at +12, `-inf` is silence
  - [x] MIDI clip transpose (tried and working): CLIP section has [-] [+3 st] [+] (Shift = an octave, double-click the number = back to 0), one undo step per click, up to 48 semitones either way. It belongs to the clip, not the pattern, so clips sharing a pattern can differ; it is saved in the project (optional `"transpose"`), applied in playback and offline render, and shown in the clip's note preview. A note pushed outside C-2..G8 (0..127) is left out, not folded back. The piano roll still shows the notes as written
  - [ ] Audio clip pitch (needs a pitch shifter)
  - [x] Inspector tabs: TRACK / SENDS / CLIP are three tabs in a row at the top of the panel (same look as the browser's tabs) instead of three headings you fold; one section shows at a time, the tab row stays put while the content scrolls, switching tabs scrolls back to the top. The open tab is not saved in settings. Tried and working
  - [x] FX chain (built-in effects): every track and every return bus has 8 effect slots (`FxChain`), run in order after the CLAP plugin and before the sends and fader (bus: before the bus fader). Effects: Delay (time, feedback, mix) and Filter (low / high-pass, cutoff). The inspector's 4th tab FX shows one chain at a time; the top button steps through "Track: name", Bus 1, Bus 2 ...; per effect: On button (bypass), name, x (remove), a slider per setting (double-click = default; the Filter's mode is a button that steps), "+ Delay" / "+ Filter" at the bottom. Add, remove, bypass and each finished slider drag are one undo step each (removing keeps the effect, so undo brings back its settings). Saved in the project (optional `"fx"` on tracks and buses, settings by name; an effect this version does not know is skipped), copied by Duplicate track, rendered by Render. The audio thread never waits: taking an effect out waits (UI side, at most one block) until the audio thread has let go of it. Tried and working: effects on tracks and buses, pre / post sends into a bus effect, undo / redo, bypass, save and reopen. Fixed after trying: the return buses' level bars now fall like the tracks' do, and stopping used to clear the effects' tails at once (no old echo at the next play). Tried and working: after Stop or Pause the effects keep running on silence for 5 seconds, so echoes and reverb fade out; Stop clears the effects when the next play starts (Play pressed during a tail cuts it), Pause does not (resume goes on). Only when some track or bus has an effect. Not done: reordering effects, a muted or removed track's tail (it is cut), effect latency for delay compensation (the two effects have none), a real window for each effect, more effects (reverb, EQ, compressor)
  - [ ] Reorder effects in a chain: each effect row has ^ and v buttons that swap it with the next effect above / below (empty slots are skipped). One click is one undo step. The two effects are off the audio thread for at most one block while they swap (a short dry gap, nothing is allocated). The order is saved (slot numbers). Tried and working: moving up and down, undo and redo of a move and of an effect's value (changes made inside a plugin's own window are not undo steps). Not done: drag to reorder
  - [ ] CLAP plugins in the FX chain: the FX tab has "+ Plugin..." under "+ Delay" / "+ Filter"; it opens a search box (ready for typing) and lists the first 12 installed CLAP effects (audio-effect plugins only) that match, with a Cancel row; type to narrow it (case ignored, matches name and vendor). First try found two bugs, fixed in the next commit: the list stopped at 64 plugins (Surge XT was past it), and the host reported CLAP version 0.0.0, so plugins that check it (LSP) refused to be created. A plugin takes a slot like a built-in effect (add / remove / bypass undo, copied by Duplicate track, saved in the project as path + id + name). The PLUGINS tab lists the same plugins (name, vendor) with a Rescan button. Folders scanned, on a background thread at start: `~/.clap`, `/usr/lib/clap`, `/usr/local/lib/clap`, `$CLAP_PATH`, plus any `clap_path=/some/folder` lines in `settings.conf`. A plugin that cannot be found or loaded when a project opens stays in its slot as "(missing) name", passes the sound through, and is saved again with the same path and id. Each plugin is loaded in this process and never moved in memory (a moved instance would leave the plugin with a dangling host pointer). Tried and working: Surge XT Effect and LSP's A/B Tester load into a bus chain, and they come back after save and reopen. Tried and working (Surge XT Effect, LSP A/B Tester): the plugin's window opens and closes, values changed in it are kept when the window is closed and reopened, and are saved in the project and restored on open. Tried and working: the sound goes through them (Surge XT Effect, LSP delay). Each plugin row has an "Open window" / "Close window" button (only for a plugin that has a window): the plugin opens its own floating window (X11 first, then Wayland), closed by the button or the window's own close. The host gives plugins timers, file-descriptor watches, callbacks and a thread check (the UI loop wakes every 16 ms while a plugin window is open). The plugin's own settings are saved in the project (`"state"`, base64, inside the effect's `"plugin"`), copied by Duplicate track, and kept when the plugin is missing at open. Taking the plugin out of the chain (remove, undo of an add) closes its window. A plugin with no floating window (Surge XT is one: JUCE plugins only draw inside a host window) gets a plain window made by AURA (`PluginWindow`, SDL on X11, fixed size taken from the plugin, follows the plugin's resize requests, closed by its close button); native Wayland SDL is not supported for that. Worked with Surge XT. Fixed after trying: LSP warned "start_processing on wrong thread", the host's thread check now answers "audio thread" for those two calls. Settings changed in the window are not undo steps. LSP Slapback Delay Stereo: tried and working. It first gave no change of sound and its window values were not kept; the cause was that the host refused the settings a plugin hands out when its window is changed (LSP applies a window change only after the host gives it back, and AURA does not process effects while stopped). The host now takes those events, gives them back on the next block, marks the settings as changed, and when nothing plays it runs one idle block on silence (output thrown away) so the change is applied and saved while stopped. Window values are kept after closing and reopening the window and after saving and reopening the project. The host also gives a plugin the audio ports it declares (mono ports get L+R mixed down and are copied to both sides, extra outputs are dropped) and names a plugin that reports a processing error on stderr; each plugin's ports are written once to stderr (\"AURA: plugin X audio ports: in [2] out [2]\"). A "convolution: samplerate mismatch preset:48000 host:44100" line on CachyOS comes from a plugin, not AURA (AURA's engine ran at 44100 there). Not done: transport info for the plugin, a plugin's own settings shown as sliders in AURA
  - [x] Bottom FX tab: a third tab FX next to MIXER / PIANO ROLL (docked only: it has no pop-out or window button, and dragging it out does nothing). It shows the effect picked in the inspector: `<` `>` step through the chain's effects, the name and the chain, an On button, an Open / Close window button for a plugin, and the settings as wide sliders (as many columns as fit, 200 px each at least; double-click = default, a choice is a button; each finished drag is one undo step). In the inspector, click an effect's name to pick it (that also shows the FX tab, unless the bottom panel is folded). While the FX tab is on screen the inspector's list is slim (no sliders); when it is not (other tab, folded, both other tabs floating) the sliders stay in the inspector, so nothing is out of reach. The open tab is saved (`bottom_tab=2`). Tried and working (1080p, Delay's three sliders in the tab). Also tried and working: Filter, a plugin's Open window button in the tab, a folded panel (the sliders are back in the inspector). Not done: a graphical view (curves, meters) for the built-in effects
  - [x] Sidechain for plugins with a second audio input (a compressor ducking from a kick): the effect's row (inspector) and the FX tab get a "Sidechain: <track>" button; each click steps to the next track (none, track 1, 2 ...; removed tracks and tracks that would make a loop are skipped; one undo step per click). The listened-to sound is that track's output after its fader and pan (a muted track gives silence), and the mixer renders that track first, whatever the track order. Works on track and return-bus chains. A loop made some other way (a file edited by hand) is rendered in track order with the loop-back silent. The source is saved with the effect (`"sidechain"`, the track's place in the file); removing a track clears or shifts it. Tried and working with LSP Sidechain Compressor Stereo (set to External: it ducks with the source track's pulses; feed-forward / feed-back listen to the plugin's own input, not the sidechain). Also checked with a fake plugin: ducking, muted source, fader, loop, remove a track, save and reopen, undo. Not tried: a sidechain on a return bus, save and reopen with a sidechain set in the real app. Not done: a choice of tap (before the fader / after the effects), sidechain from a return bus, a button that shows the signal level of the sidechain
  - [ ] Setting for pre-send mute: "Mute kills everything" or "Mute does not kill pre-sends" (idea)
  - [ ] Select several tracks at once, e.g. to colour their strips in one go (idea)
  - [ ] Inspector: track Input / Output (input: see the Recording item, now one global choice in the settings box; output needs routing to a bus)
  - [x] Undo for volume, pan, mute and solo: tried and working in the inspector, the mixer strips, the bus strips, the detached mixer window and the M / S buttons in the timeline's track headers, one step each (a drag that ends where it began adds none). Not undoable yet: the master fader
  - [x] Mixer M / S buttons use the same inverted look as the track header buttons when on (dark fill, light letter), so they show in the blueprint theme. Tried and working (blueprint theme too)
  - [ ] Resample files with a non-project sample rate instead of refusing them
  - [ ] Load WAVs off the UI thread (a big file freezes the UI while it loads)
  - [ ] Free loaded clip data that no clip uses any more (kept until exit now) 
- [ ] **Window detach**
  - [x] Floating in-app bottom panel (FLOAT / DOCK, drag title bar, resize edges)
  - [x] Each bottom tab (MIXER, PIANO ROLL) floats on its own
  - [x] Floating side panels (left browser, right inspector)
  - [x] Remember floating state, position and size in settings
  - [x] Resize cursor on the floating panel's edges; resize from every edge and corner
  - [x] Folded side panel is a strip like the folded bottom panel, with a pop-out button
  - [x] Double-click on the title only docks after a first click on the title
  - [x] Side panel popup minimum size 240 x 220; browser text wraps when small 
  - [ ] Real OS windows (2nd SDL window + shared GL context)
    - [x] `OsWindow` (own window, shared-texture GL context, own `QuadBatch`, input from routed SDL events); `UiWindow::setExtraEventHandler` routes other windows' mouse / window events
    - [x] MIXER tab in its own OS window (`DetachedMixer`): Shift+F2 or the strip button pops it out, the window's close button re-docks it
    - [x] While the mixer is in its window it is a floating tab without an in-app frame: gone from the tab strip, and the bottom panel goes away when no tab is left
    - [x] Pop-out button in the bottom strip (atlas icon `PopOut`: two windows, one behind the other; swap the drawing if the designer picks another), Shift+F1/F2/F3 = the shown bottom tab in its own window (Shift+F1/F3 not wired yet)
    - [x] Pop-out button on the floating panel title bar (left of DOCK)
    - [x] The mixer window's position and size are saved (once it has been still for 0.4 s) and it reopens on start if it was open; a saved place that is no longer on a display falls back to a default (centred on the other monitor, or near the bottom of the only one)
    - [x] Restoring clamps the rect into the display's usable area (title bar always reachable); native Wayland: only the size is restored, the compositor places the window
    - [x] PIANO ROLL in its own OS window (Shift+F2 on the roll tab, strip button, double-click a clip raises it); same state and undo as the docked roll; SNAP buttons in a strip on top; both windows padded like the in-app floating panel; its place is saved like the mixer's
    - [ ] Browser and inspector in OS windows (Shift+F1 / Shift+F3). Needs a plan for dragging a file from the browser window onto a timeline lane (the mouse is captured by the browser window)
    - [x] Shortcuts typed in the extra window (Ctrl+Z, Space ...) and text boxes there; native Wayland: size works, placement is the compositor's (tested on KDE Wayland / weston); Delete and Ctrl+C/V keys in the roll window work
    - [x] Tried and working: OS window input counts as activity (the loop keeps its fast rate while you scroll in an OS window), the mixer window's focus blocks document keys (Delete no longer reaches a clip under the main window's last pointer position), the main window clears its hover when the pointer leaves
    - [x] Pin on top: a thumbtack button at the right end of the strip on top of each OS window (the mixer window gets the strip too; its body is 22 px lower, default height 300 -> 322), saved per window (`float_osmixer_pin`, `float_osroll_pin`), reapplied when the window opens. Hidden on native Wayland (SDL cannot do it there; the window manager's title bar menu has "Always on top"). Tried and working
    - [ ] Browser window with drag to the timeline: `SDL_CaptureMouse` reports coordinates relative to the capturing window, so turn them into main window coordinates with `SDL_GetGlobalMouseState` minus `SDL_GetWindowPosition`. Native Wayland reports no global position: fall back to "add to the selected track" (double-click or context menu)
    - [ ] One small interface for panel windows (`update`, `render`, `placement`, `hadInput`, `hasKeyboardFocus`, pin) so a browser or inspector window is a few lines; the roll and mixer windows repeat the same open / place / dock code in `UiMain`
    - [ ] Keys and menu for the windows: "dock all windows" key, window titles with the project name, F11 fullscreen for the roll window
    - [x] Track menu in its own window (`OsPopupMenu`): right-click a mixer strip (docked tab: in-app menu, selects that track; mixer OS window: a borderless menu window, one window per open list). Works under X11 (checked: menu, Colour submenu, pick). Needs a readable screen position, so none on native Wayland. Not yet tried: menu near a screen edge / on a second monitor, keys (arrows / Enter / Esc) in the menu window
    - [x] Menu window: a click on another window closes it; menus from the main window, ruler, docked mixer, docked roll and `+ Track`, plus the roll and mixer windows; "Menus: in window / own window" setting. Checked: edges, second monitor, keys, a main window split over two displays (the menu uses the display most of the window is on). Presses also come from the pointer state, so it works under an X11 grab (checked under X11)
    - [x] Rename in the mixer: mouse caret / drag-select works in the strip box (docked and own window); any other click in the main window ends the edit
    - [ ] Menus from the roll window and a "Menus: in window / own window" setting
    - [ ] OS windows render after the main window's vsync swap and swap with interval 0: they trail the main window by about a frame and can tear without a compositor. Try rendering them before the main swap (check on a real display first)
    - [ ] Typing in the track rename box while an OS window has the focus: text input still goes to the main window
    - [x] Video driver: X11 (XWayland) by default, falls back to SDL's default if X11 fails; `SDL_VIDEODRIVER=wayland` still forces native Wayland. Tried and working. Still to look at: soft picture at fractional display scale under XWayland

---

## Wire existing engine features into the UI
*The engine already has these; they need a way to reach them from the UI.*

- [x] **Automation lanes**
  - [x] Show / edit `AutomationLane` breakpoints under a track (volume, pan). Design: a lane per parameter under its track or return bus (picked from a dropdown), the curve belongs to the track and not to a clip (moving a clip does not move it). Automation clips / loopable items may come later. Steps:
    - [x] 1. Automation points are stored in beats (not frames) so a tempo change or another sample rate keeps the curve with the music: `AutomationPoint::beat`, `valueAtBeat`, `valueAtFrame(frame, framesPerBeat)`, `evaluateBlock(..., framesPerBeat, ...)`. Project format is now 3 (always written as 3); a format 1 or 2 lane with `"frame"` points is converted at open with the file's own tempo and sample rate. The offline render and the CLAP parameter helper take `framesPerBeat`. Built, not yet tried in the app (nothing creates lanes in the UI yet; checked with a test: lane maths, tempo change, save / load, a format 2 file)
    - [x] 2. A stable id for what a lane controls: `AutomationTarget` (parse / `toString` / `describeTarget`). It is the text already saved as `targetParam`: `track.gain`, `track.pan`, `track.mute` (`bus.` is read as the same), `send.<n>.level`, `fx.<slot>.<type>.<knob name>` for a built-in effect, `fx.<slot>.clap.<plugin id>#<param id>` for a CLAP parameter (an older `fx.<slot>.clap.#<param id>` is still read, for any plugin). The effect type is part of the id, so a lane whose slot now holds another effect, or nothing, is not valid: it is kept in the file and does nothing. Text this version does not know is kept and written back unchanged. `describeTarget` gives the range, default, label and "toggle" (Hold only) for the UI. A CLAP effect's parameters are automated since 8f; moving an effect must rewrite its lanes with `withFxSlot` (part of step 6). Built, not yet tried in the app (checked with a test: parse and write back 20 texts, ranges, moved / missing effects, a bus)
    - [x] 3. A shape per segment, stored on the point it starts at (`AutomationShape`): Linear, Hold (staircase, jumps at the next point) and Smooth (cosine S-curve, flat at both ends, never overshoots). `valueAtBeat` / `valueAtFrame` / `evaluateBlock` handle all three; `setShape(index, shape)`; a replaced point keeps its shape. Saved as `"shape": "hold" | "smooth"` on a point (left out for Linear, so format 3 files from before this step still load). `describeTarget().toggle` says when only Hold makes sense (mute, choices); the UI (step 6) enforces it. A CLAP parameter helper still sends the point values as steps. Built, not yet tried in the app (checked with a test: the three shapes, edge cases, block vs point values, save / load, a file without shapes)
    - [x] 4. The mixer plays the lanes, live and in the offline render (same code): once per block while playing (not for the tails after stop), audio thread, no locks or allocation. Each track and each return bus owns an `AutomationRig`: the UI thread publishes a whole new set of lanes, the audio thread reads the old or the new one, and the old one is freed only after the audio thread let go (the same handshake as `FxChain::remove`). Knobs: track / bus gain, pan, mute, a track's send level, a built-in effect's knob (`FxChain::automateParam`; the type and knob name must match, the value is kept inside the knob's range, Choice knobs round). A lane is read for the sound it works on: with plugin delay compensation a fader, pan or send reads `slowestTrack` samples before the playhead, a bus fader reads `total`, an effect knob reads the latency of the effects before it (never before song start). Lanes are saved and loaded with the project (tracks and return buses, `"automationLanes"`), copied by Duplicate track, and travel with a track through remove / undo. Needs the mixer's tempo source (`setMidiSource`), which the app and the render set. Known: the fader stays where the lane left it when playback stops (and after a render); a CLAP plugin's own parameters do nothing yet. Built, not yet tried in the app (nothing makes a lane in the UI yet: add one by hand to a track in the `.aura` file; checked with tests: gain / pan / mute / send / effect knob lanes, delay compensation shift, tail blocks, a bus lane, duplicate, the offline WAV, threads publishing while rendering under ASan / UBSan and TSan)
    - [x] 5. The faders, pan knobs, send sliders, mute buttons and effect sliders already show the lane's value while it plays (they read the same value the mixer writes). A hand move wins until the next play: before writing a knob the mixer checks it is still what the lane wrote last block; if not, somebody moved it and that lane leaves that knob alone until playback starts again (`restartAutomation`, called when play is pressed and when a render starts). Works for every kind of knob without touching the UI code, and for undo / redo too. Limits: a hand move to exactly the value the lane wrote is not noticed (nothing changed); there is no sign yet on the knob that a lane drives it or that it is overridden (belongs to the lane UI, step 6); while stopped the knobs do not follow the playhead. Built, not yet tried in the app (checked with tests: gain, mute, send, effect knobs and a bus fader overridden and taken back after `restartAutomation`, an untouched lane keeps following, mutation check with the detection off, TSan)
    - [x] 6. Lane UI, in three parts:
      - [x] 6a. Show the lanes (read only): an "A" button in the track header (next to M and S) opens or closes the automation lanes under the track (saved with the project as `automationOpen`). Each lane is a row of 64 px: guide lines at 0 / 25 / 50 / 75 / 100 %, the curve (2 px line) with a soft fill in the track's colour, a small square on every point; Hold shows as a staircase, Smooth as an S. The name of the knob and its range are in the header column; a lane whose knob is not there any more is named "(unavailable)" and draws nothing. An open track with no lanes shows "No automation lanes". Clicks in the lane rows select the track. Built, not yet tried in the app (checked: compiles; the curve drawing was rendered to a picture with a test; the text and header column were not seen)
      - [x] 6b. Edit the curve: double-click on empty lane space adds a point, drag moves it (beat snapped like clips, value kept in the knob's range, a switch jumps between off and on), right-click on a point deletes it, right-click on a segment steps its shape Linear / Hold / Smooth (a switch has only Hold). One gesture is one undo step (`SetAutomationCommand` swaps the track's lane set). Not done: the knob's value shown while dragging
      - [x] 6c. Add and remove lanes on tracks: a "+ lane" button under the lanes opens a scrolling list of the knobs that have no lane yet (gain, pan, mute, the sends, every knob of the track's effects), an "x" on each lane removes it, both one undo step; moving an effect up or down carries its lanes with it (and undo brings them back)
      - [x] 6d. Removing an effect takes its lanes with it in the same undo step (undo brings both back); a small red square on a fader, pan dial, mute button or FX slider that a lane with points drives; the value ("-6.0 dB", "30% L", "Muted") beside the mouse while a point is dragged. Esc closes the "+ lane" list. The readout for an FX or CLAP lane is a plain number, and there is none while bending a segment
      - [x] 6e. Leftovers: the red square on a fader / pan / mute / FX slider turns hollow when a hand move has taken the knob from its lane (until the next play; not shown for a lane in W mode); the "+ lane" list has a search row (type to filter by words, case ignored; Backspace, paste; a click in the row keeps the list open; Esc closes it; while it is open the editing shortcuts are off); the AUTO button is saved with the project (a project that has AUTO on shows "*" when it is switched). Not done: touch mode for keyboard / MIDI knob changes (AURA has no MIDI controller input yet and typed values are one-shot), Enter in the search row does not pick the first match
    - [x] 7. Lanes are saved and loaded with the project, copied with Duplicate track and rendered offline with the same code as live: done together with step 4
    - [x] 8. Later:
      - [x] 8a. Record knob moves: each lane has an "R" button (not saved). While playing, the moment you move that lane's knob by hand, the lane lets go of it and from then until you stop, the knob's value is recorded once a block (latch); at stop it becomes points (a knob is thinned to within 0.4 % of its range, a switch keeps its changes as a staircase) that replace what the lane had in that time range, one undo step. A jump back (loop) or more than a beat forward (seek) starts a new take. Lanes must exist first; the "R" button cycles off / R (latch) / T (touch); faders, pan, mute, sends and effect knobs of tracks and buses all work (lanes for a bus only exist in the file for now)
      - [x] 8b. Touch mode and the take shown while recording (built, not yet tried): the lane's button cycles off / R (latch) / T (touch). In touch mode only the time the mouse button is held is recorded; on release the lane takes the knob back, and a later touch is a new take. What is being recorded is drawn on the lane in the "loud" colour until you stop, then it becomes points
      - [x] 8b2. Write mode and the AUTO button. The lane's arm button now cycles off, R (latch), T (touch), W (write): W records the knob's value from the moment play starts, whatever the hand does, and replaces that stretch of the lane when playback stops (the lane does not drive the knob while it is on). AUTO (a red curve-icon button right next to RECORD in the transport bar; it was in the timeline title row, where it vanished in narrow windows): while it is on and the song plays, a knob that no lane drives and that is moved by hand (fader, pan, mute, a send, a built-in effect knob, a CLAP parameter moved in the plugin's window) is recorded from the move until stop, and at stop a lane is made for it (the value before the move is kept up to the move). One undo step for everything. Not done: touch mode knows only the mouse (a knob changed by keyboard or a MIDI controller is only recorded in R / W), a knob that a lane drives (even an unarmed one) is not recorded by AUTO, AUTO is not saved, only the first 8 knobs of each effect and 8 touched plugin parameters per track are watched
      - [x] 8c. Curve tension handles (built, not yet tried): a small handle sits halfway along each linear or smooth segment that is not flat; drag it up or down to bend the segment (it follows the mouse, tension -1 .. 1, never overshoots), double-click straightens it, one undo step. Saved as an optional "tension" on the point (0 is not written); recording keeps the tension of the points it leaves
      - [x] 8d. Automation items: a lane can hold items (a pattern of points, a start and a length; longer than the pattern = it loops; items that use the same pattern are linked). Where an item plays it replaces the lane's own curve; outside the items the lane's own points apply as before. In three parts:
        - [x] 8d-1. Model, playback, save / load and drawing: `AutomationItem` / `AutomationPattern` in `AutomationLane`, optional "patterns" and "items" in the file, the item strip along the top of each lane row, a tinted band where an item plays, the lane's own points hidden under an item; double-click on the strip makes a 4-beat item from the curve that is there, right-click on an item in the strip deletes it; recording over an item replaces it. CLAP parameter lanes (not in the app yet) ignore items
        - [x] 8d-2. Items move, resize and copy: drag an item's strip to move it (snapped to the grid, items re-sort when they pass each other), drag its right edge to change its length (longer than the pattern loops it; it stops at the next item), Ctrl-drag makes a linked copy (a Ctrl-click without moving makes none). One undo step each
        - [x] 8d-3. Edit the points inside an item: add (double-click), move, delete (right-click), change shape (right-click on a segment) and bend, all on the first run of the pattern; the change shows in every linked item. Double-click an item's strip when it is linked = "make unique" (it gets its own copy of the pattern). Shift-drag an item's right edge changes the pattern length (linked items follow). One undo step each. Repeats and the cut-off part of a pattern can't be edited
      - [x] 8e. Lanes for return buses: each return bus has a thin row under the last track (its name and an "A" button); the "A" button opens its lanes, which work exactly like a track's (+ lane for gain / pan / mute / the bus's effect knobs, R / T record, x remove, points, items, bend, all with undo). Whether a bus's lanes are open is saved with the project
      - [x] 8f. Lanes for the parameters of a CLAP effect in the FX chain: "+ lane" lists the plugin's automatable parameters (hidden, read-only and non-automatable ones are left out) under the effect's slot, named `FX n Plugin: Module/Parameter`; a long list scrolls 4 rows per wheel step. While playing, the lane hands the plugin its value as small steps (one event per 32 frames where the value changed) from the audio thread; a switch (a stepped 0..1 parameter) is a Hold-only lane, a longer list of choices is a plain lane and the plugin rounds. Moving the knob in the plugin's own window makes the lane let go until the next play, and an armed lane (R / T) records it like the built-in knobs. A lane carries the plugin's id, so another plugin in that slot is not driven. Not done: the plugin's value is not shown on the lane while it is moved from the plugin window, hundreds of parameters have no search box, and no gesture-based touch (T follows the mouse button, not the plugin window's grab)
      - [x] 8g. Master gain lane (user-confirmed): a "Master" row after the return buses with an "A" button and a Gain lane (0 to 1.5, the fader's range), played by `Mixer::applyAutomation` into the engine's master gain (`Mixer::attachMasterGain`), a hand on the fader wins until the next play, Auto / R record it, saved as `master` in the project, undo like any lane. The mixer marks a driven master fader; the bounce uses the master fader and the lane (built, not yet tried: the render drives a private copy of the fader level, applied per block with a glide; the live fader is not touched; the master mute button is not applied). Not done: master pan / mute / effects (the master has none)
      - [x] 8h. Bus pane: the return buses and the master moved out of the track stack into a pane under the tracks (own names column, scrollbar and wheel, shared time scroll / zoom, at most half of the timeline). The line between the panes can be dragged (up-down cursor; the split is a share of the height, 10% to 90% for each pane, so it follows a window resize; double-click = automatic again; not saved with the project). The master fader in the mixer shows the red square when the master lane drives it, hollow after a hand move (built, not yet tried). The "+ lane" list stays open with "(nothing left to add)" when every lane is already there. Not done: the pane stays the same height whatever is open until it hits the half (unless dragged); selecting a bus or the master does not show it in the inspector; the track pane is not scrolled to a selected track
- [x] **Project save / load** *(tried in the real app)*
  - [x] Save with `Ctrl+S`: `untitled.aura` in the browser's folder the first time (never over an existing file), then the same file. Format 2 keeps tracks, audio and MIDI clips, patterns, colours, gain / pan / mute / solo, sends, return buses, tempo, time signature and the loop. Format 1 files still open.
  - [x] Open: double-click a `.aura` file in the browser FILES tab. Asks once (same double-click again) when there are unsaved changes. A bad file, a missing WAV or a WAV of another sample rate leaves the current project untouched.
  - [x] Save As (`Ctrl+Shift+S`, a name box in the window) and Open (`Ctrl+O`, a list of the `.aura` files in the project folder and the browser folder, newest first). Tried and working. Asks before replacing an existing file (Enter again). Opening with unsaved changes asks once, like the browser double-click.
  - [x] Unsaved changes: `*` in the window title, and closing the window the first time only warns (close again within 6 seconds to quit). Tried and working.
  - [ ] Save As / Open box fixes, built, not yet tried: the highlighted row sits inside the list border (it covered the top line); a double-click opens only when both clicks are on the same row (two quick clicks on different rows used to open the second); mouse in the Save As name box (click puts the cursor, drag selects, double-click selects all). Not done: copy / paste in the name box
  - [x] Open a project from the command line (`aura my.aura`) and from the file manager (double-click) via `packaging/install-file-association.sh`. Tried on Ubuntu and CachyOS (some file managers pass a `file://` address, now handled).
  - [ ] Open recent, reopen the last project on start
  - [ ] Open with a missing WAV: offer to skip that clip instead of refusing the whole project
  - [ ] The pattern store only grows: opening several projects in one run fills the 256 slots (free unused patterns)
  - [ ] Not saved yet: automation lanes, CLAP plugin settings (the chain's plugin path and id are saved), zoom / scroll, playhead
- [ ] **Recording**
  - [x] Computer keyboard as a MIDI keyboard: piano button after the metronome; Z and Q rows = white keys, S/D/G/H/J and number row = black keys, two octaves and a few more; Left / Right arrow shifts the octave; plays the selected MIDI track live, also while stopped; S and U shortcuts are off while it is on
  - [ ] Not done for the computer keyboard: velocity (fixed 100)
  - [x] MIDI controllers (tried by hand with the settings box, plug and unplug, including the release of a vanished controller's held notes): `MidiInput` opens one ALSA sequencer port "AURA: MIDI In"; `MidiPorts` lists the controllers (ports that send MIDI), connects and disconnects them; the settings box has a "MIDI controllers" section with a toggle per controller found (any number at once, saved as `midi_controller=` lines by name, connected again at every start, rescanned every 2 s so plugging in works); the notes (with their velocity) play and record on the armed MIDI track, else the selected one, like the computer keyboard; CC 123 / 120 let go of every note; a controller that is unplugged or switched off in the box lets go of the notes it still holds (also ends them in a MIDI take). Sustain pedal (CC 64), pitch wheel (+-2 semitones) and mod wheel (CC 1, vibrato up to +-0.5 semitone) play on the armed / selected MIDI track's synth (built, not yet tried with a real controller; tested with a test program); a recorded note lasts until the pedal comes up; Pedal and wheels are automation lanes too ("+ lane" on a MIDI track: Sustain pedal, Pitch wheel, Mod wheel; a hand on the controller takes a lane over until the next play, Auto records them into new lanes, saved as `midi.sustain` / `midi.bend` / `midi.mod`; stopping the song puts the pedal and wheels back; built, not yet tried with a real controller, tested with a test program). The computer keyboard's sustain pedal is the Tab key while the piano keys are on (built, not yet tried). Not done: other CCs, a mixer mark for a driven pedal / wheel, wheel / pedal values kept while the song is stopped after a lane, per-controller track routing, channel filter, MIDI clock / transport, MIDI output, more than 6 controllers in the list, the note time is the time the UI handled it (up to one frame late)
  - [x] MIDI recording, first version: arm a MIDI track, Record, play the keys, Stop = a new pattern and clip; any number of MIDI tracks can be armed (each takes the notes its Input setting accepts, all land as one undo step; built, not yet tried). Live clip with the notes while recording is built, not yet tried. Not done: quantize, overdub / loop recording, replacing the clips under the take, count-in, notes held when the take is cut by a playhead jump
  - [x] Input level meter, input monitoring and count-in: while a take runs the armed audio track's header meter (and its mixer strip) shows the input level instead of the track's output; per-track "Monitor" button in the inspector copies the input to the output while a take runs (direct, no effects, about 10-20 ms late), "Count-in: off / 1 bar / 2 bars" plays clicks first when Record is pressed with the transport stopped (the audio thread plays them and then starts the song, the take file is cut at that moment), also with the metronome off; Stop or Record during the count-in cancels it. Not done: the meter while only armed (the input is opened by Record), monitoring through the track's effects and fader, a monitor level, count-in when the transport is playing, a count-in click level
  - [x] Track input: inspector TRACK tab, under Mute / Solo. Audio track: Both / Left / Right (replaces the "Record input" button of the settings box; an old `record_input=` line is ignored). MIDI track: source button (All inputs, Computer keyboard, each controller found) and Channel [-] / [+] (all or 1..16); the armed MIDI track (else the selected one) takes only the notes its input accepts, from the keyboard and from the controllers; a note is let go only by the input that holds it (an input = ALSA client + port: a keyboard with "private", "master" and "mackie control" ports has three, each its own source; the first version matched on the client only, so every port counted as the first one and picking "master" played nothing). Saved in the project (`input` object, only when not the default), kept by Duplicate track, one undo step. Not done: other MIDI controls (CC) are not filtered by input, a controller's notes cannot go to another track than the armed / selected one (needs several tracks armed)
  - [ ] Several tracks armed at once (built, not yet tried): any number of MIDI tracks (a note goes to every armed track whose source / channel accepts it, `HeldNotes` remembers who holds what) and up to 8 audio tracks (one take file each; tracks on one device share one capture through `RecordSession::Follower`, tracks on different devices open each device; the takes load together and land as one undo step). Per-track Monitor and Offset: see the next item. Not done: input channels beyond a stereo pair, the audio takes and the MIDI takes of one recording are two undo steps
  - [ ] The main window remembers its place (built, not yet tried): position, size and whether it is maximized are saved (`float_main*` lines in `settings.conf`, saved once the window has been still for 0.4 s) and it opens the same way; a saved place that is no longer on a display opens centred. A maximized window goes back to its normal rect when restored. Native Wayland does not let a program place its window, so there only the size and the maximized state come back; a window snapped by the desktop (half screen, tiled) comes back as the same rect where placement works (X11), not as "snapped"
  - [ ] The same note from two inputs (built, not yet tried; `HeldNotes` was tested with a test program, the keyboard and a controller were not): a note held by the computer keyboard and by a controller (or two controllers) on one track plays once and ends when the last one lets go (it used to end when the first let go, although the other key was still down). Up to 4 holders of one pitch per track
  - [ ] Switch lanes (Mute, Sustain pedal, on/off effect knobs) only step (built, not yet tried): an item made from the curve of a switch lane started with a linear point, so it ramped from 0 to 1 and showed a bend handle; it now starts with a hold point, and a switch lane never shows bend handles. A ramp already saved in a switch lane stays until its point is deleted and added again
  - [ ] Automation points only on the selected lane (built, not yet tried): a click on an automation row selects that lane; only the selected lane draws its points and bend handles, the others show just the graph. The first click on a lane that is not selected only selects it (no point is taken or added by it; a double-click adds a point as before); right-click delete needs the lane to be selected; a click in the clip lanes clears it. The strip of items works on any lane
  - [ ] Transparency, second part (built, not yet tried): the selected range and the loop tint are half see-through (same look, the beat lines show in them); a coloured track's clip body is its colour at 50%; in an automation row the beat lines are drawn under everything, the item bands and the fill under the curve are see-through (50%), the bar at the top of an item covers the lines; a line between a track and its automation rows (lane and names)
  - [ ] Beat lines in the automation lanes (built, not yet tried): the lines (bar lines stronger) run over the whole height of every automation row, also through the item bands and the area under the curve, so a point can be placed on a beat by eye and the snap steps can be seen
  - [ ] Clips are see-through (built, not yet tried): a clip's body is 50% paper (`kClipBodyAlpha` in `TimelineWidget.cpp`; 1 = solid, 0 = nothing), so the beat lines, the selected range and the loop tint show through it dimmed; the header bar stays solid
  - [ ] Track names column: the wheel scrolls the tracks up / down also over the names (it did only over the lanes); the record dot of a scrolled-off row is cut at the top of the list like the buttons (it showed above the list). Built, not yet tried
  - [x] MIDI source as a popup list (tried by hand: list at the mouse with the current source ticked, Computer keyboard and a controller each play only their own notes, undo / redo after each pick, an unplugged controller stays listed as "(not found)", MIDI and audio tracks each open their own list): the MIDI track's source button opens the same popup list as the audio device button (All inputs, Computer keyboard, a line, then each controller found; tick on the current one, one undo step "MIDI Input") instead of stepping on each click
  - [ ] Per-track Monitor and record offset (built, not yet tried; compile-checked only): the inspector's TRACK tab of an audio track has a "Monitor: on (headphones) / off" button and an "Offset" row (`-` / `+`, Shift = 10 ms, click the value = auto) replacing the global "Monitor input" setting; one monitor ring per take, summed on the audio thread; both are saved in the project (`monitor`, `offsetMs`) and undoable. Not done: a monitor mark in the timeline header, a monitor level
  - [x] Input device list and program capture (tried by hand: the popup with undo / redo, recording Firefox through pause and resume, a second track on pipewire at the same time, the "not playing" error; the program listing and `parec` reading were also tested with a stand-in `parec` script and sample `pactl` text): the device button opens a popup list at the mouse (tick on the current one, one undo step) instead of stepping with a click, and the list ends with the programs that play sound now ("Program: Firefox", saved as the device `app:Firefox`); the take runs `parec --monitor-stream=<stream>` (stereo float, resampled to the project rate by the server) and puts silence where the program was silent. A program that closes its stream is followed (its data is dropped, its new stream is recorded; tried by hand, also Record pressed while Firefox is paused and then Play, which recorded the system's output before this, and with Monitor input on and off; up to 0.2 s of the wrong sound can still get in before it is noticed). Not done: a program's several streams are not mixed (first one not paused); a program that has no stream when Record is pressed is refused; the MIDI source button is still click-to-cycle; no pure-ALSA way (needs `parec`); record offset for programs is the same estimate as for devices
  - [ ] Audio input device per track (built, not yet tried): a device button under Both / Left / Right in the TRACK tab (System default, pipewire, pulse, each sound card; saved in the project, undo, Duplicate copies it); the take opens that device, else `capture_device=`. Not done: a device that fails to open only shows the error when Record is pressed
  - [ ] Recording overruns (built, not yet tried): when the input device overruns, the lost stretch is now filled with silence (its length from the clock), so the rest of the take stays where it was played; before, it was cut out and everything after it came too early. A card opened directly (`sysdefault:`, `hw:`) has a 200 ms capture buffer (was 50; a sound server such as pulse or pipewire stays at 50 ms, a bigger buffer there only added delay) and the capture thread asks for SCHED_FIFO priority 60. The "lost some sound" toast still says how many frames. Not done: a per-device record offset (a sound card read directly has a different delay than pipewire: `record_offset_ms=` in settings.conf moves every take), a calibrate button (play a click, record it, measure)
  - [ ] Audio recording, first version (built, not yet tried by hand; the file writing and the channel choice were tested with a test program, the timeline click with simulated mouse frames, the sound card part was not tried at all): `RecordSession` (ALSA capture on its own thread, `WavRecorder` writes the WAV), the red dot in an audio track's header arms it (one track at a time), a Record button after Stop, a "REC" clip that grows on the track, the take is added as a clip at stop (one undo step), a settings button for both / left / right input, `capture_device=` and `record_offset_ms=` in `settings.conf`. Input level meter, monitoring and count-in are built (see the next item), not yet tried. Not done: punch in / out or recording inside the loop (a jump back ends the take), a device picker in the app, a per-track input in the inspector, measuring the latency (the offset is an estimate), recording on several tracks at once, a take is stopped when a track is removed or another project is opened (the file stays on disk), a take that is longer than the disk can write fast enough drops frames (reported)
- [ ] **Export**
  - [x] Render... button in the transport bar: bounces the project to `<name> render.wav` next to the project (never over a file), a slice per frame on the UI thread with a percentage on the button; the engine is stopped meanwhile and restarts after; click again to cancel (no half file left). Checked in the app (spectrum looks right, engine restarts, cancel leaves no file)
  - [ ] Listen to a render: audio clips with fades, MIDI tracks, sends, mute / solo
  - [ ] Render dialog: file name and folder, whole project or loop region, FLAC / 24-bit, tail length. The button hides below about 800 px of bar width
  - [ ] Render keeps the loop region and the metronome out (by design for now); hosted CLAP plugins are not checked in a render
- [ ] **Sends and plugins**
  - [ ] Send knobs on mixer strips and return-bus strips
  - [x] CLAP plugins in the inspector's chain: add, bypass, remove and open the plugin window work (tried). Built-in effects: see the FX chain item above
  
## Misc
*Engine and housekeeping tasks that don't belong to a specific phase.*

- [ ] _(nothing logged yet)_

---

## Issues
*Known bugs and rough edges. Move an item to Done / delete it once fixed.*

- [ ] _(nothing logged yet)_

---

## Done
*Anything done under Features, Wire existing engine features into the UI, Misc and Issues. Skipped phases list*

- [x] **Extended CLAP Hosting**
  - [x] Forward MIDI/note events (`clap_event_note`) and `Transport` state (`clap_event_transport`) to CLAP plugins per audio block
  - [x] Removed the unused `LatencyCompensator` class (`syncClapPluginLatency`); `LatencyCompensator.hpp/.cpp` now only hold `SampleDelayLine`, which the mixer, the offline render and the click use. Built, no change in sound expected
  - [x] Settings dropdown: "Click: follows the sound / on the playhead" (saved as `click_follows_sound=`, default follows). Follows: the metronome is delayed by `totalLatencySamples()` so it stays with the mix you hear. On the playhead: no delay, the click is early by that much but matches the playhead and grid. Tried and working
  - [x] Forward parameter changes / automation (`clap_event_param_value`) to CLAP plugins per block
  - [x] Wire `ClapPluginInstance` into `Mixer` tracks and return buses
- [x] **UI Polish & Additional Widgets**
  - [x] Route live audio/track levels through `Mixer` tracks so per-track and master peak meters animate dynamically in the UI
  - [x] Add UV / textured quad support and four-rectangle box outlines to `QuadBatch` / `Layout2D` for glyph rendering and widget borders
  - [x] Add bar:beat.ticks, BPM, playhead time, and track/strip labels using `FontAtlas`
  - [x] Mouse hit-testing for transport buttons, timeline (ruler scrub, scrollbars, wheel) and mixer (faders, pan dials, M/S, master)
  - [x] Transport play / pause / stop / seek interaction
  - [x] Mixer auto-collapses when the window is too short (`computeMainLayout` + `mixerVisible`)
  - [x] Manual panel collapse/toggle (button or key for mixer / browser / inspector)
  - [x] Implement fragment-shader / edge-AA + premultiplied alpha blending for `QuadBatch` (smooth anti-aliased circles, pointers, and edges while preserving crisp 1px borders, text, and `ScissorGuard` draw order)
- [x] **Panel layout**
  - [x] Resizable splitters (browser | timeline | inspector, timeline / bottom panel); double-click grip = collapse
  - [x] Chevron collapse in each panel header + 3 view toggles in the transport bar (merges with "Manual panel collapse/toggle")
  - [x] Auto-collapse order on small windows: inspector, browser, bottom
- [x] **Clip editing on the timeline**
  - [x] Select, move (snap to 1/16) and delete clips; clip list swaps atomically so editing works during playback
  - [x] Trim start/end by dragging clip edges, split at the playhead (`S`), duplicate (`Ctrl+D`)
  - [x] Undo / redo (`Ctrl+Z`, `Ctrl+Shift+Z`) through `UndoStack` for clip edits
  - [x] Drag a clip to another track
  - [x] Fade handles on clips (`fadeInFrames` / `fadeOutFrames`)
  - [x] Undo / redo for piano roll edits
  - [x] Undo / redo for track rename
  - [x] Undo / redo for track add, duplicate, remove and colour
- [x] **Track list safety**
  - [x] `Mixer` supports adding tracks safely while the audio thread runs (fixed 32-slot array + atomic count)
  - [x] Safe track removal (a `removed` flag the audio thread skips, with memory freed only while the engine is stopped, or an immutable track list swap)
- [x] **Frame pacing**
  - [x] Idle-frame throttle (350 ms hold window, 33 ms idle wait)
  - [x] App settings: max FPS and idle wait (replaces the fixed 33 ms idle wait)
- [x] **Piano roll follow-ups**
  - [x] Play the edited `MidiClip` live (needs a thread-safe note hand-off to the audio thread, then `MidiClipScheduler` -> `PolySynth`)
  - [x] Clip selection (the piano roll edits one demo clip made in `UiMain`), multi-select, note copy/paste
  - [x] Notes drawn in the piano roll past the end of their clip are silent
  - [x] Piano roll clip end: the roll already shades the part of the pattern outside the open clip and fades notes wholly outside it (the silent ones), since 4718ee1; tried and working (the shading is enough). Maybe add later: a solid line and a label at the clip's start / end, and fade a note that is only partly inside
  - [x] Roll edits undo per gesture; an empty roll shows a hint; duplicating a MIDI track copies its notes

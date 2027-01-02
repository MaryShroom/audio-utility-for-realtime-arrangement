# AURA: Audio Utility for Realtime Arrangement

A Linux DAW in C++20. ALSA for audio, SDL2 + OpenGL 3.3 Core for the UI (custom pixel-space widgets, no ImGui).
Repo: https://github.com/MaryShroom/audio-utility-for-realtime-arrangement. Early (`0.1.0-dev`). Read `TODO.md` for what is built and what is next.

## Build and run

Ubuntu 24.04. Packages are listed in `README.md` (build-essential, cmake, ninja, libasound2-dev, SDL2 and GL dev packages for the UI).

```bash
cmake -B build-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug -DAURA_ENABLE_UI=ON
cmake --build build-debug
./build-debug/aura
```

- Without `-DAURA_ENABLE_UI=ON` it builds the headless version.
- Sanitizer builds (ASan + UBSan) are in `README.md`. Use them for anything that touches threads or memory.
- There is no automated test suite yet. Check changes by building, running, and (for logic) a small throwaway test program.
- Sound and the window cannot be tested without a real ALSA device and display. Say what was and was not run.

## Layout

Headers are in `include/`, sources in `src/`; a bare name means its `.hpp` and `.cpp` (several are header-only: `PolySynth`, `MidiClip`, `TrackInput`, `AudioClip`, `Metronome`, `ClipCommands`, `TrackCommands`, `Automation*` except the recorder and target). UI names are under `ui/`.

| Subsystem | Owns | Key files |
|---|---|---|
| Audio I/O | ALSA output, audio thread, headless entry | `AudioEngine`, `AlsaOutput`, `Main.cpp` |
| Mixing and FX | Tracks, buses, sends, FX chains, latency compensation | `Mixer`, `FxChain`, `LatencyCompensator`, `effects/` |
| CLAP hosting | Plugin scan, instances, plugin windows | `ClapScanner`, `ClapHost`, `effects/ClapEffect`, `ui/PluginWindow` |
| Audio clips | WAV data, loading, audio track clip lists | `AudioTrack`, `AudioClip`, `AudioClipData`, `AudioLoader`, `DrWavImpl.cpp` |
| MIDI and synth | Patterns, scheduling, controller input, synth | `MidiTrack`, `MidiClip`, `MidiInput`, `MidiPorts`, `PolySynth`, `SynthSettings`, `TrackInput`, `HeldNotes` |
| Time and automation | Transport, metronome, lanes, knob recording | `Transport`, `Metronome`, `Automation*` |
| Recording | Capture, WAV writer thread, input monitoring | `RecordSession`, `AudioCapture`, `ProgramCapture`, `AudioDevices`, `AudioRecorder`, `MonitorRing` |
| Project and render | `.aura` JSON, load/save glue, offline bounce | `ProjectSerializer`, `ProjectIO`, `ui/ProjectController`, `ui/RenderController`, `Json`, `OfflineRenderer` |
| Undo | Command stack, clip and track edits | `UndoStack`, `ClipCommands.hpp`, `TrackCommands.hpp` |
| UI shell | Main loop (owns every widget's `*State` struct, feeds input once per frame, applies what the widgets ask for), windows, settings, engine snapshot | `UiMain.cpp`, `UiAudioCallback`, `UiWindow`, `OsWindow`, `DetachedMixer`, `OsPopupMenu`, `AppSettings`, `UiSnapshot`, `AuraVersion` |
| UI widgets | Timeline, editors, panels, dialogs | `TimelineWidget`, `PianoRollWidget`, `MixerWidget`, `InspectorWidget`, `BrowserWidget`, `*Panel*`, `TransportIndicator`, `PopupMenu`, `SettingsDropdown`, `ProjectDialog`, `Toast`; state in `TimelineState`, `PianoRollState` |
| UI drawing | Batching, text, icons, theme, geometry | `UiRenderer`, `QuadBatch`, `FontAtlas`, `Icon*`, `PaintKit`, `Text*`, `AuraTheme`, `TrackColours`, `SmoothScroll`, `FloatResize`, `PianoKeys`, `Layout2D` |

Where to change what:
- New saved field: `ProjectSerializer` (format), then `ProjectIO` (apply to live objects).
- Signal flow: `Mixer`; check `OfflineRenderer` so the bounce still matches.
- New built-in effect: `effects/`, `FxChain`, the FX UI, and `CMakeLists.txt`.
- New undoable edit: `ClipCommands.hpp` or `TrackCommands.hpp`.
- New automatable control: `AutomationTarget` (id, label, range), `Mixer::applyAutomation` (play it, and watch it for Auto recording: `KnobWatch`), `AutomationRecorder` (`targetOf`), then the timeline (`autoCandidates`, `autoValueText`).
- New per-track setting: `MixerTrack` in `Mixer.hpp`, a command in `ClipCommands.hpp` or `TrackCommands.hpp` (one gesture = one undo step), `ProjectSerializer` and `ProjectIO`, then `InspectorWidget`.
- Code that runs on the audio thread (`AudioEngine`, `Mixer::renderMaster` and what it calls, `MidiTrack::renderBlock`): no allocation, no locks, no blocking. The UI thread talks to it through atomics and lock-free queues.
- Mouse input state: `MouseInputState` in `ui/Layout2D.hpp`, filled by `UiWindow`.
- Third-party code: `third_party/` (check `third_party/licenses/` when adding a library).

## Rules that matter

**Audio thread.** The audio callback must never allocate, lock, or block.
- The UI thread builds data, then publishes it atomically (clip lists with hazard pointers, `MidiPatternStore::publish`, the track count).
- `Mixer` has a fixed array of 32 tracks (`kMaxTracks`). Removing a track only sets a soft `removed` flag.
- Routing: every track sums straight into the master (the direct sum) and can also send to return buses: up to 16 sends per track (`kMaxSendsPerTrack`) and 16 return buses (`kMaxReturnBuses`). A bus has no sends of its own. The master strip only holds the master fader (its gain lane). Plugin delay compensation holds the direct sum back for the slowest bus, so a change to the signal flow must keep that and the offline bounce in step.
- Stopping and starting the engine needs `snd_pcm_prepare` before it writes again (`AlsaOutput::prepare`).

**Undo.** One finished gesture is one undo step (a drag is one step, not one per frame). Commands live in `ClipCommands.hpp`. Undo and redo are global, but blocked while a note drag is active.

**UI input.**
- Widgets are pixel-space and read `MouseInputState`, whose one-frame flags (`xxxPressed`) are reset every frame in `UiWindow::pollEvents`.
- Layout numbers are named `k...` constants in the widget. Do not scatter magic numbers.
- Shortcuts that act on the document must be off while a text box (track rename) has focus. Copy, cut, paste and select all must still work inside it.
- Things that would hide the + Track button or other controls when the window is wide or narrow are bugs. Test at several window sizes.

**MIDI patterns.** Clips point at a pattern by id. Several clips can share one pattern (shown with a linked marker in the clip header). Duplicate copies the notes, a shared duplicate links them, Make Unique separates them.

## Working style

- The maintainer applies changes and runs all git commands. Do not commit or push.
- **More code, less prose:** Skip long explanations, recaps, and filler. Lead with the code snippet (for small/medium changes) or a whole file / `git apply` patch (for large changes), followed by a 1–3 line plain-English summary of what changed and why.
- **Take every bug seriously (do not be nonchalant):** Flag real bugs, edge cases, UB, and RT-safety violations directly and clearly. Do not brush off issues as "probably fine," "minor," or "harmless."
- **Be specific and concrete:** Name the exact file, function, line, and fix. Avoid vague advice.
- Build with `-Wall -Wextra -Wpedantic` (set in `CMakeLists.txt`) and leave no new warnings. Add the `#include` for every std type you use instead of relying on another header.
- Keep commit messages to one meaningful line (`area: what changed`).
- Prefer simple, readable code, with a comment where the reason is not obvious.
- Keep `TODO.md` current. Tick an item only when it works in the real app.
- Do not claim something works unless it was run. Say what was checked and what was not.
- When you add a new engine/UI `.hpp` or `.cpp` under `include/` or `src/` that isn’t a one-off local helper, update the Layout module map (or the “Where to change what” list) in the same change.
- New headers get a 1–2 line file-top summary only; no Doxygen noise. Comment non-obvious contracts (RT, ownership, units), not obvious getters.
- Rename or remove a mapped type — update the same row.

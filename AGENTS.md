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

- `include/` and `src/`: the engine. `AudioEngine` (ALSA thread), `Mixer`, `AudioTrack`, `MidiTrack` + `MidiPatternStore`, `Transport`, `UndoStack`, `ClipCommands.hpp` / `TrackCommands.hpp`.
- `include/ui/` and `src/ui/`: widgets (`TimelineWidget`, `PianoRollWidget`, `MixerWidget`, `PopupMenu`, `SidePanel`, `BottomPanel`), the renderer (`QuadBatch`, `UiRenderer`, `FontAtlas`, `IconAtlas`), and window and input (`UiWindow`, `Layout2D.hpp` holds `MouseInputState`).
- `src/UiMain.cpp`: the UI main loop. It owns the state structs, passes input to the widgets once per frame, and applies what they ask for.
- `third_party/`: vendored single-header libraries (check `third_party/licenses/` when adding one).

## Rules that matter

**Audio thread.** The audio callback must never allocate, lock, or block.
- The UI thread builds data, then publishes it atomically (clip lists with hazard pointers, `MidiPatternStore::publish`, the track count).
- `Mixer` has a fixed array of 32 tracks. Removing a track only sets a soft `removed` flag.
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
- Keep commit messages to one meaningful line (`area: what changed`).
- Prefer simple, readable code, with a comment where the reason is not obvious.
- Keep `TODO.md` current. Tick an item only when it works in the real app.
- Do not claim something works unless it was run. Say what was checked and what was not.

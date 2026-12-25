# AURA features

Linux DAW (Ubuntu 24.04+), C++20, CMake + Ninja, ALSA, SDL2 + OpenGL 3.3.
Compared with `TODO.md` on `main` at `1e22822` (2026-12-25).

A checked box in `TODO.md` is treated as implemented. A box that says "built, not yet tried" is implemented in code and not confirmed in the running app. An open box with no "built" note is not implemented.

## Engine

Playback is a dedicated audio thread. ALSA is configured with explicit period size, period count, and software thresholds. Underruns and suspends are recovered without sleeping on the thread. The process callback is a raw function pointer. The thread asks for `SCHED_FIFO` and falls back to `SCHED_RR`; without an `rtprio` limit it stays a normal thread and logs that.

The mixer is a fixed 32-track array. Adding a track publishes it with an atomic count. Removing a track only sets a flag; memory is freed while the engine is stopped. Each track has gain, constant-power pan, mute, solo, and a peak meter. The master bus has gain, a soft limiter, mute, and a peak meter. Gain changes are smoothed per frame.

Audio clips are float PCM from WAV (`dr_wav`). Sample rate must match the project. Mono is copied to both channels. Overlapping clips are summed. Fades are applied at clip edges. Clip gain is applied on the audio thread and in the offline render.

MIDI notes live in patterns. Clips on a track point at a pattern by id and add start, length, offset, and transpose. Each MIDI track has its own 16-voice synth (triangle by default, ADSR). Scheduling is in sample frames. A seek or a tempo change releases hanging notes and turns on notes the playhead lands inside. Playback loops with a sample-accurate wrap. The metronome clicks on the beat, including across the loop start.

Sends are pre or post fader, up to 16 slots and 16 return buses. CLAP 1.2.11 plugins can be loaded on tracks and return buses. The host forwards notes, transport, and parameter changes, and compensates reported plugin latency.

Recording captures ALSA input through a lock-free ring into a WAV written on another thread. The record buttons in the UI are not connected.

Projects save as JSON (`.aura`, format 2): tracks, audio and MIDI clips, patterns, colours, mixer state, sends, return buses, tempo, time signature, and the loop. Format 1 files still open. Not saved: automation, CLAP plugins, per-track synth settings, zoom, scroll, playhead.

Offline render runs the graph faster than real time to a WAV. The transport Render button writes `<name> render.wav` beside the project, shows progress, and can cancel. The loop and the metronome are left out. CLAP plugins in a render are not checked.

Automation breakpoints exist in the engine (volume, pan, filter cutoff) and are not shown or edited in the UI.

Built-in effects (one-pole filter, stereo delay) exist behind `AudioEffect`. They are not on a per-track effect slot.

## Arrangement and transport

The window is a transport bar, a timeline, a browser, an inspector, and a bottom panel (mixer and piano roll). Panels dock, float inside the app, fold, and resize. Splitters collapse on double-click. Small windows hide the inspector, then the browser, then the bottom panel.

Transport: play, pause, stop, seek, BPM, time signature, bar:beat display, metronome toggle, follow-playhead, undo and redo buttons. Settings store theme, max FPS, idle frame pacing, snap, and follow.

Timeline: waveforms, MIDI note previews, snap (off / bar / 1/4 / 1/8 / 1/16), zoom slider and wheel, scrollbars, ruler scrub, playhead. Clips select, move, trim, split (`S`), duplicate (`Ctrl+D`), delete, and drag between tracks of the same kind. Fades have handles. Undo covers clip edits, piano-roll edits, and track add, duplicate, remove, rename, and colour. Lanes fold. Collapse-all, expand-all, and per-lane height are in the code and not yet tried in the app.

Loop: drag a range, loop on or off, drag the edges. The loop is stored in the project. Loop edits are not undoable, and the wrap has no crossfade.

Piano roll: draw, move, resize, delete, velocity lane, zoom, snap. It edits the pattern of the selected MIDI clip. Notes past the clip end are silent. The roll does not draw the clip end.

Mixer: faders, pan, M/S, master fader, names, meters. Strip fader, pan, and M/S edits undo, including header M/S. Return-bus strips (name, meter, fader, pan, mute) are in the code and not yet tried. The master fader does not undo. There are no send knobs on the strips.

## Browser, inspector, files

FILES lists the start folder, expands folders, and scrolls. Drag a `.wav` onto an audio lane (undoable). Wrong sample rate, MIDI lanes, and files over 256 MB are refused. A dropped WAV is read on a worker thread. Double-click a `.aura` file to open it. `aura project.aura` and a file-manager association work, including `file://` URLs.

CLIPS lists pattern and audio cards. New pattern, drag onto a lane, rename, duplicate, delete. Deleting a pattern hides it; the slot is not freed, and its clips are not removed. The PLUGINS tab is a placeholder.

The inspector is three tabs: TRACK, SENDS, CLIP. TRACK: name, colour, volume, pan, mute, solo. CLIP: MIDI pattern info, make unique, duplicate, transpose (per clip, saved, applied in playback and render, not drawn in the piano roll). Audio clip: start, length, fades, gain slider, typed gain in dB, waveform drawn at that gain. SENDS: on/off, bus, pre/post, level, add send, add bus. These inspector controls are in the code; `TODO.md` still marks most of them not yet tried. There is no FX chain and no track input/output routing.

Save (`Ctrl+S`), Save As (`Ctrl+Shift+S`), and Open (`Ctrl+O`) are implemented. The title shows `*` when dirty, and the first close only warns. Not built: recent files, reopen last project, skip a missing WAV instead of refusing the file.

Toasts report save, open, drop, and errors. Themes are Paper, Dark, and Blueprint, saved in `settings.conf`.

## Extra windows

The mixer and the piano roll can each be a real OS window (Shift+F2 or the pop-out button). Position and size are saved. On Wayland only the size is restored. The roll window has snap buttons. Track menus can be their own windows under X11, including from the mixer window. Native Wayland uses the in-app menu.

Not done: browser and inspector as OS windows, document shortcuts while an extra window is focused, pin-on-top confirmed in the app, drag from a browser window onto the timeline.

## Not implemented

- LV2 and VST3 hosting
- Per-track synth settings (waveform, ADSR) in the UI and the project file
- A CLAP or built-in effect slot on each MIDI track
- Automation lanes in the UI
- Record arm and the record transport button
- Markers (the strip above the ruler is empty)
- Resampling clips to the project sample rate
- Freeing unused audio buffers and unused pattern slots
- Audio-clip pitch
- Plugin UI, bypass, and a plugin chain in the inspector
- Render dialog (name, folder, loop range, FLAC, tail)
- User theme from a JSON file

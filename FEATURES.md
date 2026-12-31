# AURA features

Linux DAW (Ubuntu 24.04+), C++20, CMake + Ninja, ALSA, SDL2 + OpenGL 3.3.
Compared with `TODO.md` on `main` at `a4670e0` plus the CLAP-in-chain patch and the bottom FX tab (2026-12-26).

A checked box in `TODO.md` is treated as implemented. A box that says "built, not yet tried" is implemented in code and not confirmed in the running app. An open box with no "built" note is not implemented.

## Engine

Playback is a dedicated audio thread. ALSA is configured with explicit period size, period count, and software thresholds. Underruns and suspends are recovered without sleeping on the thread. The process callback is a raw function pointer. The thread asks for `SCHED_FIFO` and falls back to `SCHED_RR`; without an `rtprio` limit it stays a normal thread and logs that.

The mixer is a fixed 32-track array. Adding a track publishes it with an atomic count. Removing a track only sets a flag; memory is freed while the engine is stopped. Each track has gain, constant-power pan, mute, solo, and a peak meter. The master bus has gain, a soft limiter, mute, and a peak meter. Gain changes are smoothed per frame.

Audio clips are float PCM from WAV (`dr_wav`). Sample rate must match the project. Mono is copied to both channels. Overlapping clips are summed. Fades are applied at clip edges. Clip gain is applied on the audio thread and in the offline render.

MIDI notes live in patterns. Clips on a track point at a pattern by id and add start, length, offset, and transpose. Each MIDI track has its own 16-voice synth (triangle by default, ADSR). Scheduling is in sample frames. A seek or a tempo change releases hanging notes and turns on notes the playhead lands inside. Playback loops with a sample-accurate wrap. The metronome clicks on the beat, including across the loop start.

Sends are pre or post fader, up to 16 slots and 16 return buses. CLAP 1.2.11 plugins can be loaded on tracks and return buses, and CLAP effects can sit in the FX chain. The host forwards notes, transport, and parameter changes, and compensates reported plugin latency.

Recording captures ALSA input through a lock-free ring into a WAV written on another thread. The record buttons in the UI are not connected.

A MIDI track has its own synth sound: in the inspector's TRACK tab, under M/S, four buttons pick the waveform (Sine, Saw, Sqr, Tri) and four sliders set Attack, Decay, Sustain and Release (attack, decay and release are logarithmic, from 0.5 ms up to 5 / 5 / 10 s). Dragging a slider is heard at once; double-click a slider to reset it. Each waveform click or finished drag is one undo step. The sound is saved in the project (a default sound writes nothing) and copied by Duplicate track.

Projects save as JSON (`.aura`, format 3): tracks, audio and MIDI clips, patterns, colours, mixer state, sends, return buses, tempo, time signature, and the loop. Format 1 and 2 files still open. Automation points are stored in beats (format 2 stored frames; they are converted at open). Each track and bus also saves its FX chain (built-in effect settings; for a CLAP effect the plugin path, id, and name, not its settings). Automation lanes are saved and played back, and the "A" button in a track header shows them under the track, and they can be edited there: double-click adds a point, drag moves it, right-click on a point deletes it, right-click on a segment steps its shape (linear, staircase, smooth). Each change is one undo step. A small handle halfway along a segment bends it: drag up or down, double-click to straighten. Items (in progress): double-click on the strip along the top of a lane row to make an item from the curve there; right-click it to delete; drag it to move it, drag its right edge to change its length (a longer item repeats its curve), Ctrl-drag to copy it. The points inside an item are edited like the lane's own (add, move, delete, bend); linked items follow. Double-click a linked item's strip to make it unique; Shift-drag its right edge to change the pattern length. Where an item plays it replaces the lane's own curve. The "+ lane" button under a track's lanes adds a lane for any knob (fader, pan, mute, sends, effect knobs) and the "x" on a lane removes it, also with undo. Moving an effect moves its lanes with it. Each lane has an "R" button: arm it, play, and move the knob (fader, pan, send, effect knob) by hand; what you do is recorded into the lane when you stop (one undo step). The lane button cycles off, R (record from your first move until you stop) and T (record only while the mouse button is held, then the lane takes the knob back). What is being recorded shows on the lane in red until you stop. Not saved: the armed state. The return buses have a row of their own under the last track (name and an "A" button); its lanes work like a track's, and whether they are open is saved. The parameters of a CLAP effect in the FX chain can have lanes too (they are listed in "+ lane"); moving one in the plugin's own window makes the lane let go, and an armed lane records it. A lane's arm button cycles R (latch), T (touch) and W (write: records from the start of play whatever the hand does). The AUTO button (a small red curve icon, in the transport bar right next to the RECORD button) records a knob that no lane drives when it is moved while playing, and makes a lane for it at stop. Removing an effect also removes its lanes (one undo step; undo brings both back). A fader, pan dial, mute button or FX slider that a lane drives shows a small red square; it is hollow when a hand move has taken the knob from the lane (until the next play; not for a lane in W mode). The "+ lane" list has a search row: type words to narrow the list (case ignored), Backspace deletes, paste works, Esc closes the list. The AUTO button is saved with the project. While a point is dragged, its value is shown beside the mouse. Not saved: CLAP plugin settings, zoom, scroll, playhead.

Offline render runs the graph faster than real time to a WAV. The transport Render button writes `<name> render.wav` beside the project, shows progress, and can cancel. The loop and the metronome are left out. CLAP plugins in a render are not checked.

Automation breakpoints exist in the engine (volume, pan, filter cutoff) and are not shown or edited in the UI.

Every track and every return bus has an FX chain of 8 slots behind `AudioEffect`, run after the track's CLAP plugin and before the sends and fader (bus: before the bus fader). Built-in effects: stereo delay and one-pole filter. CLAP effects (audio-effect plugins found in `~/.clap`, `/usr/lib/clap`, `/usr/local/lib/clap`, `$CLAP_PATH`, and `clap_path=` lines in `settings.conf`) load into the same slots. Each CLAP slot has an Open window button: the plugin shows its own floating window (X11, else Wayland); a plugin that has none gets a plain AURA window to draw into (X11 only, fixed size). The host serves the plugin's timers, file-descriptor watches and callbacks, and gives the plugin the audio ports it declares (mono ports are mixed down and copied to both sides). A plugin with a sidechain input listens to the track picked with its Sidechain button (the sound after that track's fader; none = silence). The plugin's settings are saved in the project and come back on open (kept even if the plugin is missing). Window changes are not undo steps. Plugin latency compensation: see the Mixer notes (a plugin that reports latency is aligned automatically; a change it announces is picked up while running; the FX tab shows the latency). A plugin missing at open stays as a "(missing)" pass-through slot and keeps its path. After Stop or Pause, effects keep running on silence for 5 seconds so echoes fade out; Stop clears them at the next Play, Pause does not. Each effect row has ^ and v buttons to move it up or down the chain (undoable). The bottom panel has a third tab, FX (docked only), with the picked effect's settings as wide sliders; the inspector's list is then slim. Not done: drag to reorder, tails of muted or removed tracks.

## Arrangement and transport

The window is a transport bar, a timeline, a browser, an inspector, and a bottom panel (mixer and piano roll). Panels dock, float inside the app, fold, and resize. Splitters collapse on double-click. Small windows hide the inspector, then the browser, then the bottom panel.

Transport: play, pause, stop, seek, BPM, time signature, bar:beat display, metronome toggle, follow-playhead, undo and redo buttons. Settings store theme, max FPS, idle frame pacing, snap, and follow.

Timeline: waveforms, MIDI note previews, snap (off / bar / 1/4 / 1/8 / 1/16), zoom slider and wheel, scrollbars, ruler scrub, playhead. Clips select, move, trim, split (`S`), duplicate (`Ctrl+D`), delete, and drag between tracks of the same kind. Fades have handles. Undo covers clip edits, piano-roll edits, and track add, duplicate, remove, rename, and colour. Lanes fold. Collapse-all, expand-all, and per-lane height are in the code and not yet tried in the app.

Loop: drag a range, loop on or off, drag the edges. The loop is stored in the project. Loop edits are not undoable, and the wrap has no crossfade.

Piano roll: draw, move, resize, delete, velocity lane, zoom, snap. It edits the pattern of the selected MIDI clip. Notes past the clip end are silent: the roll shades the part of the pattern outside the open clip and fades the notes wholly outside it.

Computer keyboard as a piano: the piano button in the transport bar (after the metronome) turns it on and off. While it is on the selected MIDI track plays what you type, also when nothing is playing, and the button shows the note of the lowest key (C3). Layout, by key position so it also works on other layouts: Z X C V B N M are the white keys of the lower octave with S D G H J as its black keys; Q W E R T Y U I O P are the upper octave with 2 3 5 6 7 9 0 as its black keys. Left / Right arrow moves everything an octave down / up. Velocity is fixed. The S and U shortcuts do not work while it is on (Ctrl and Alt combinations, Delete and the rest still do); keys typed into a text box never play. With no MIDI track selected nothing sounds. It is not saved with the project and does not record yet.

MIDI recording (in progress): arm a MIDI track with its red dot (this also turns the piano button on, and the keys then play the armed track), press Record, play on the computer keyboard, press Stop. While you record, a red "REC" clip grows on the track with the notes so far (a held key shows as a growing bar). The notes become a new pattern ("<track> take N") and a clip of it on that track, starting where the playhead was when Record began (one undo step, "Record MIDI"); the clip is as long as the take, rounded up to whole beats, at least one beat. Notes are not quantized. The playhead is about one output buffer ahead of what you hear, and the notes are moved back by that much. If a clip is already where the take starts, the notes are only saved as a pattern (CLIPS list) and a toast says so; if a clip starts later, the new clip stops before it. Record with an audio and a MIDI track armed records both. A muted track keeps its live notes running silently (unmuting while a key is held brings the note back).

Mixer: faders, pan, M/S, master fader, names, meters. Strip fader, pan, and M/S edits undo, including header M/S. Return-bus strips (name, meter, fader, pan, mute) are in the code and not yet tried; their meters fall like the tracks'. The master fader does not undo. There are no send knobs on the strips.

Audio recording (in progress): the red dot in a track's header arms that track (one audio track and one MIDI track at a time). The Record button in the transport bar (right after Stop) opens the input, starts playback from the playhead if it is not playing, and records until you press Stop, Pause or Record again, or the playhead jumps back (loop or seek). A red "REC" clip grows on the armed track with the wave so far; at stop the take becomes a clip on that track (one undo step, "Record"). The take is a stereo 32-bit float WAV named `<project> take N.wav`, in the project's folder (the browser's folder before the first save), never over an earlier take. The input is the ALSA device `capture_device=` in `settings.conf` (default `default`); the settings box has a button for both channels, left only or right only (a one-channel choice is copied to both sides, a mono device is made stereo). The device must run at the project's sample rate. The start of the take is cut by the sound's round trip (about the output buffer plus one capture period, or `record_offset_ms=` in `settings.conf`) so the take lines up with what you heard; this is an estimate, not a measurement. A gap from an input overrun is reported when the take ends. Existing clips on the track play while you record.

## Browser, inspector, files

FILES lists the start folder, expands folders, and scrolls. Drag a `.wav` onto an audio lane (undoable). Wrong sample rate, MIDI lanes, and files over 256 MB are refused. A dropped WAV is read on a worker thread. Double-click a `.aura` file to open it. `aura project.aura` and a file-manager association work, including `file://` URLs.

CLIPS lists pattern and audio cards. New pattern, drag onto a lane, rename, duplicate, delete. Deleting a pattern hides it; the slot is not freed, and its clips are not removed. PLUGINS lists the scanned CLAP effects (name, vendor) with a Rescan button; it is built and not yet tried.

The inspector is four tabs: TRACK, SENDS, CLIP, FX. TRACK: name, colour, volume, pan, mute, solo. CLIP: MIDI pattern info, make unique, duplicate, transpose (per clip, saved, applied in playback and render, not drawn in the piano roll). Audio clip: start, length, fades, gain slider, typed gain in dB, waveform drawn at that gain. SENDS: on/off, bus, pre/post, level, add send, add bus. These inspector controls are in the code; `TODO.md` still marks most of them not yet tried. FX: a target button steps through the track and each return bus; each slot has On, name, remove, and a slider per setting; "+ Delay", "+ Filter", "+ Plugin..." add effects (the plugin picker has a search box and shows 12 matches at a time). Add, remove, bypass, and each slider drag undo. There is no track input/output routing.

Save (`Ctrl+S`), Save As (`Ctrl+Shift+S`), and Open (`Ctrl+O`) are implemented. The title shows `*` when dirty, and the first close only warns. Not built: recent files, reopen last project, skip a missing WAV instead of refusing the file.

Toasts report save, open, drop, and errors. Themes are Paper, Dark, and Blueprint, saved in `settings.conf`. The settings box also picks whether the metronome click follows the sound (delayed with the mix for plugin latency, default) or plays at song time on the playhead.

## Extra windows

The mixer and the piano roll can each be a real OS window (Shift+F2 or the pop-out button). Position and size are saved. On Wayland only the size is restored. The roll window has snap buttons. Track menus can be their own windows under X11, including from the mixer window. Native Wayland uses the in-app menu.

Not done: browser and inspector as OS windows, document shortcuts while an extra window is focused, pin-on-top confirmed in the app, drag from a browser window onto the timeline.

## Not implemented

- LV2 and VST3 hosting
- A CLAP or built-in effect slot on each MIDI track
- Audio recording: monitoring while recording, an input level meter, count-in, punch in/out, a choice of input per track, recording MIDI with the record button, several armed tracks at once
- Markers (the strip above the ruler is empty)
- Resampling clips to the project sample rate
- Freeing unused audio buffers and unused pattern slots
- Audio-clip pitch
- Plugin settings as sliders inside AURA
- Render dialog (name, folder, loop range, FLAC, tail)
- User theme from a JSON file

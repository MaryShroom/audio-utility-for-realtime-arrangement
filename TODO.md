# AURA — Audio Utility for Realtime Arrangement
> **Target Platform:** Linux (Ubuntu 24.04+) | **Language:** C++20 | **Build System:** CMake + Ninja | **Audio Backend:** ALSA

---

## Phase 1: Audio Output & Basic Synthesis (Simple)
*Goal: Get clean, reliable sound out of your speakers without files, timelines, or plugins.*

- [x] **Project & Build Setup**
  - [x] Configure `CMakeLists.txt` with C++20, Ninja generator, and `ALSA::ALSA`
  - [x] Separate headers (`include/`) and implementation files (`src/`)
- [x] **Audio Backend Connection**
  - [x] Wrap ALSA PCM output stream in an RAII class (`AlsaOutput`)
  - [x] Handle ALSA buffer underruns (`-EPIPE`) gracefully
- [x] **Sample Rate & Buffer Loop / Callback**
  - [x] Configure sample rate (`48000` Hz), stereo channels, and frame-based period buffers
  - [x] Refactor blocking write loop into a dedicated audio engine thread / callback abstraction
- [x] **Basic Oscillators**
  - [x] Implement `SineOscillator`
  - [x] Add `SquareOscillator`, `SawtoothOscillator`, and `TriangleOscillator` (or a unified `Oscillator` base/waveform enum)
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

- [ ] **MIDI Input & Parsing**
  - [ ] Open ALSA Sequencer (`snd_seq_*`) or integrate `RtMidi` for hardware/virtual MIDI input
  - [ ] Parse Note On, Note Off, and Control Change (CC) messages into lightweight structs
- [ ] **Tempo, Beats & Time Signature**
  - [ ] Add BPM and time signature (e.g., `4/4`) to `Transport`
  - [ ] Implement conversions between musical time (bars, beats, PPQ ticks) and sample positions ($\text{samples\_per\_beat} = \frac{\text{sample\_rate} \times 60.0}{\text{bpm}}$)
- [ ] **Piano Roll / Step Data Model**
  - [ ] Represent MIDI notes (`pitch`, `velocity`, `startBeat`, `durationBeats`) inside a `MidiClip`
  - [ ] Schedule MIDI events accurately within each audio processing block
- [ ] **Polyphonic Synthesizer**
  - [ ] Convert MIDI note numbers to frequencies ($f = 440 \times 2^{(n - 69) / 12}$)
  - [ ] Implement an `AdsrEnvelope` generator (Attack, Decay, Sustain, Release)
  - [ ] Build a `PolySynth` voice manager supporting multiple simultaneous notes and voice stealing
- [ ] **Metronome / Click Track**
  - [ ] Generate accented downbeat and regular beat clicks synced to `Transport` BPM

---

## Phase 4: Recording, Editing & Arrangement
*Goal: Turn the playback engine into an interactive production and recording workspace.*

- [ ] **Audio Input Recording**
  - [ ] Open ALSA PCM capture stream (`SND_PCM_STREAM_CAPTURE`)
  - [ ] Use a lock-free Single-Producer Single-Consumer (SPSC) ring buffer to pass recorded samples from the audio thread to a disk-writer `std::jthread`
  - [ ] Save recorded audio directly to WAV files without blocking real-time playback
- [ ] **Non-Destructive Clip Editing**
  - [ ] Support trimming clip start/end points without modifying underlying audio buffers
  - [ ] Support splitting clips at a playhead position and duplicating regions
  - [ ] Apply short linear/cosine fade-ins and fade-outs at clip boundaries to prevent clicks
- [ ] **Automation Lanes**
  - [ ] Store timestamped automation breakpoints for parameters (volume, pan, filter cutoff)
  - [ ] Interpolate parameter values smoothly per block or per sample during playback
- [ ] **Project Save / Load**
  - [ ] Serialize project metadata, tracks, clips, MIDI patterns, tempo, and automation to disk (e.g., JSON via `nlohmann/json`)
  - [ ] Restore full session state and reload referenced audio files cleanly

---

## Phase 5: Plugin Hosting, UI & Full DAW Features (Full-Fledged)
*Goal: Scale AURA into a complete digital audio workstation.*

- [ ] **Plugin Hosting (LV2 / CLAP / VST3)**
  - [ ] Choose primary Linux plugin standard (CLAP or LV2 recommended to start)
  - [ ] Dynamically load external instruments and effects and pass audio/MIDI buffers and parameter updates per block
- [ ] **Graphical User Interface**
  - [ ] Integrate GUI framework (e.g., Dear ImGui + SDL2/OpenGL) decoupled from the real-time audio thread
  - [ ] Render timeline arrangement view, audio waveforms, piano roll editor, mixer faders, and transport bar
- [ ] **Aux / Send Buses & Routing**
  - [ ] Support pre/post-fader sends from tracks to shared return buses (reverb/delay) and submix groups
- [ ] **Offline Rendering (Export / Bounce)**
  - [ ] Run the audio graph faster than real time (disconnected from ALSA hardware timing) to render mixes directly to WAV/FLAC
- [ ] **Undo / Redo & Latency Compensation**
  - [ ] Implement Command pattern history stack for non-destructive edits
  - [ ] Measure plugin/effect processing latency and align tracks automatically (Plugin Delay Compensation)

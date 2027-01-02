#pragma once

#include "ui/Layout2D.hpp"
#include "ui/FontAtlas.hpp"
#include "ui/IconAtlas.hpp"
#include "ui/TextDraw.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace aura::ui {

class QuadBatch;

// What the inspector shows. UiMain fills it every frame from the selected track / clip.
struct InspectorView {
    bool hasTrack{false};
    int track{-1};
    std::string trackName;
    std::uint8_t colour{0};
    bool midi{false};
    float gain{1.0f};
    float pan{0.0f};
    bool mute{false};
    bool solo{false};
    int clipCount{0};
    // MIDI track: its synth sound. `synthWave` is a SynthWaveform (0 sine, 1 saw, 2 square, 3 triangle);
    // `synth` holds attack, decay (seconds), sustain (0..1) and release (seconds).
    int synthWave{1};
    std::array<float, 4> synth{0.01f, 0.1f, 0.7f, 0.2f};
    // Where a take on this track comes from. Audio track: `audioInput` 0 both channels, 1 left, 2 right.
    // MIDI track: `midiSource` is the text of the source button, `midiChannel` 0 = every channel, 1..16.
    int audioInput{0};
    std::string midiSource{"All inputs"};
    std::string audioDevice{"Default input"};   // audio track: the text of the input device button
    bool monitor{false};                        // audio track: the Monitor button is on
    std::string offsetText{"Offset: auto"};     // audio track: the text between the offset [-] and [+]
    int midiChannel{0};

    // The track's sends: on / off, which return bus, level 0..1, before or after the fader.
    // `sendSlots` of the 16 are shown; `buses` return buses exist.
    struct Send {
        bool enabled{false};
        int bus{0};
        float level{0.0f};
        bool pre{false};
    };
    std::array<Send, 16> sends{};
    int sendSlots{4};
    int buses{4};
    char busName[16][32]{};   // the return buses' names ("Bus 1" when not renamed)

    bool hasClip{false};
    int clip{-1};
    bool clipMidi{false};
    std::string clipName;          // MIDI: the pattern's name. Audio: the file's name.
    std::string clipInfo;          // MIDI: "2 bars - used x3". Audio: "stereo 48 kHz"
    int uses{0};                   // MIDI: how many clips play this pattern
    std::array<double, 4> seconds{};   // audio: start, length, fade in, fade out
    float clipGain{1.0f};              // audio: the clip's volume multiplier (1 = as recorded)
    int clipTranspose{0};              // MIDI: semitones added to the clip's notes

    // The FX tab: the effect chain of the selected track (`fxTarget` -1) or of a return bus (0..).
    // UiMain fills it from the effects themselves; `norm` is the slider position, 0..1.
    struct FxParam {
        char name[12]{};
        char text[20]{};     // the value as shown: "250 ms", "35%", "Low-pass"
        float value{0.0f};   // the real value (what undo puts back)
        float norm{0.0f};
        bool choice{false};  // a button that steps to the next choice instead of a slider
        bool driven{false};  // an automation lane with points moves it (drawn with a small red square)
        bool handed{false};  // ... and a hand move has taken it from the lane until the next play (the square is hollow)
    };
    struct FxSlot {
        bool used{false};
        bool bypassed{false};
        bool hasGui{false};    // a plugin with a window of its own: the row gets an Open button
        bool guiOpen{false};
        bool hasSidechain{false};   // a second audio input: the row gets a button that picks the track it listens to
        char sidechainName[20]{};   // that track's name, or "none"
        char name[16]{};
        std::uint32_t latency{0};   // samples this effect delays the sound by (a plugin's reported latency)
        int paramCount{0};
        std::array<FxParam, 4> params{};
    };
    static constexpr std::size_t kFxSlots = 8;   // = kMaxFxSlots
    int fxTarget{-1};
    char fxTargetName[40]{};
    bool fxAvailable{false};   // there is a chain to show (a track is selected, or a bus is the target)
    std::array<FxSlot, kFxSlots> fx{};
    int fxCount{0};
    std::uint32_t fxChainLatency{0};   // the whole chain's latency in samples (what the mixer compensates)
    double fxSampleRate{48000.0};      // to show the latency in milliseconds
    // The CLAP effects found on this computer, as "Name  (vendor)" (null: none). Shown by "+ Plugin".
    const std::vector<std::string>* fxPlugins{nullptr};
    // The bottom panel's FX tab is on screen: it holds the sliders, so the FX list here is slim.
    // (Otherwise the sliders stay in this list, so nothing is out of reach when the bottom panel is folded.)
    bool fxBottomShown{false};
};

// What the inspector remembers between frames, and what it asks UiMain to do (the *Ready flags
// are set for one frame; UiMain clears them).
struct InspectorState {
    enum Field : int { None = -1, Name = 0, Start = 1, Length = 2, FadeIn = 3, FadeOut = 4, ClipGain = 5, Filter = 6 };   // ClipGain: a dB value typed into the gain slider's place; Filter: the plugin search box

    InspectorView view;
    float scrollY{0.0f};         // how far the content is scrolled up (glides to targetScrollY)
    float targetScrollY{0.0f};   // where the wheel wants it
    int tab{0};                  // which tab is open: 0 TRACK, 1 SENDS, 2 CLIP, 3 FX (InspectorWidget::Section)

    // The text box being edited (the track name or one of the four numbers).
    int editField{None};
    int editTrack{-1};
    int editClip{-1};
    std::string editText;
    std::size_t editCursor{0}, editAnchor{0};

    // A slider being dragged: 0 none, 1 volume, 2 pan, 3 a send's level (`dragSend`), 4 the clip's gain.
    int drag{0};   // (5..8: an envelope slider of a MIDI track's synth)
    int dragTrack{-1};
    int dragSend{0};
    float dragFrom{0.0f};   // the slider's value when the drag began (for undo)

    bool gainReady{false};
    float newGain{1.0f};
    bool panReady{false};
    float newPan{0.0f};
    bool muteReady{false};
    bool soloReady{false};
    // MIDI track synth: a waveform button (one undo step), or an envelope slider held (drag kinds 5..8 = attack, decay,
    // sustain, release; the new value is `newSynthValue`, real units; the undo step comes with `commitReady`, kind 5..8).
    // The track's input: a channel button (audio), the source button (a click = the next source, UiMain knows the
    // list) or the channel [-] / [+] (MIDI); each is one undo step.
    bool audioDeviceReady{false};   // the device button: a click opens the list of inputs (UiMain knows it)
    bool monitorReady{false};       // the Monitor button (audio track)
    bool offsetReady{false};        // the record offset [-] / [+] (audio track): `offsetDelta` milliseconds, or `offsetAuto`
    int offsetDelta{0};
    bool offsetAuto{false};         // a click on the number: back to the app's value
    bool audioInputReady{false};
    int newAudioInput{0};
    bool midiSourceReady{false};
    bool midiChannelReady{false};
    int midiChannelDelta{0};
    bool synthWaveReady{false};
    int newSynthWave{1};
    bool synthAdsrReady{false};
    int synthIdx{0};
    float newSynthValue{0.0f};
    // One finished slider drag (or a double-click reset): UiMain makes it one undo step.
    // `commitKind` 1 = volume, 2 = pan, 3 = send level (`commitSend`), 4 = clip gain (a multiplier); the value already is `commitTo` on the track.
    bool commitReady{false};
    int commitKind{0};
    int commitSend{0};
    float commitFrom{0.0f};
    float commitTo{0.0f};
    bool clipGainReady{false};    // the clip's gain is being dragged (not an undo step yet)
    float newClipGain{1.0f};
    bool sendLevelReady{false};   // a send's level is being dragged (not an undo step yet)
    int sendIdx{0};
    float newSendLevel{0.0f};
    bool addSendReady{false};     // "+ Send": show one more slot (one undo step)
    bool addBusReady{false};      // "+ Bus": one more return bus (one undo step)
    bool sendEditReady{false};    // a send's button was pressed: one undo step
    int sendEditIdx{0};
    int sendEditKind{0};          // 0 on / off, 1 next return bus, 2 pre / post fader
    bool renameReady{false};
    std::string renameText;
    bool colourReady{false};
    std::uint8_t newColour{0};
    bool uniqueReady{false};
    bool duplicateReady{false};
    bool transposeReady{false};   // MIDI clip: `transposeDelta` semitones to add, or back to 0 when `transposeReset`
    int transposeDelta{0};
    bool transposeReset{false};
    // FX tab. Which chain it shows is kept here (the target button steps through track, bus 1, bus 2 ...).
    int fxTarget{-1};
    bool fxAddReady{false};       // "+ Delay" / "+ Filter": put that effect (`fxAddType`, an FxType) in the first free slot
    int fxAddType{0};
    bool fxPicking{false};        // "+ Plugin" was pressed: the tab shows the list of plugins to choose from
    std::string fxFilter;         // what was typed in the plugin search box (while typing: `editText`)
    bool fxPickReady{false};      // one was chosen: `fxPickIndex` in the list (InspectorView::fxPlugins)
    int fxPickIndex{0};
    bool fxRemoveReady{false};    // the x of slot `fxSlot`
    bool fxMoveReady{false};      // the up / down button of slot `fxSlot`: move it by `fxMoveDir` (-1 up, +1 down)
    int fxMoveDir{0};
    bool fxSidechainReady{false}; // the sidechain button of slot `fxSlot`: the next source track
    bool fxOpenReady{false};      // the Open / Close window button of slot `fxSlot` (a plugin's own window)
    bool fxBypassReady{false};    // the On button of slot `fxSlot`
    bool fxChoiceReady{false};    // a choice button (slot `fxSlot`, setting `fxParam`) was pressed: step to the next one
    bool fxResetReady{false};     // double-click on a slider: that setting back to its default
    bool fxParamReady{false};     // a slider is being dragged: the setting is `newFxNorm` (not an undo step yet)
    float newFxNorm{0.0f};
    bool fxCommitReady{false};    // the drag ended: one undo step from `fxCommitFrom` to `fxCommitTo` (real values)
    float fxCommitFrom{0.0f};
    float fxCommitTo{0.0f};
    int fxSlot{0};
    int fxParam{0};
    // The effect shown in the bottom FX tab (-1 or an empty slot: the first effect). Clicking an effect's name selects it.
    int fxSel{-1};
    bool fxSelectReady{false};    // an effect's name was clicked: UiMain shows the bottom FX tab
    // A slider of the bottom FX tab that is held (it reports through the same flags as the ones above).
    bool fxpDrag{false};
    int fxpSlot{0};
    int fxpParam{0};
    float fxpFrom{0.0f};
    bool fxDrag{false};           // a slider is held (internal)
    int fxDragSlot{0};
    int fxDragParam{0};
    float fxDragFrom{0.0f};
    bool fieldReady{false};     // a number was typed: `fieldIndex` is Start..FadeOut, `fieldSeconds` its value
    int fieldIndex{0};
    double fieldSeconds{0.0};
};

// The right panel, with four tabs: TRACK, SENDS, CLIP and FX.
class InspectorWidget {
public:
    static constexpr float kPad = 8.0f;
    static constexpr float kLabelW = 62.0f;
    static constexpr float kBoxH = 20.0f;
    static constexpr float kBtnH = 22.0f;
    static constexpr float kSwatch = 16.0f;
    static constexpr float kMinBodyW = 150.0f;
    static constexpr float kScrollbarW = 4.0f;
    static constexpr std::size_t kSectionCount = 4;   // the tabs: TRACK, SENDS, CLIP, FX
    static constexpr int kMaxPick = 12;               // the plugin list shows this many matches at most (type to narrow it)
    static constexpr float kTabH = 20.0f;             // the tab row at the top (it does not scroll)
    enum Section : std::size_t { SecTrack = 0, SecSends = 1, SecClip = 2, SecFx = 3 };
    static constexpr std::size_t kSends = 16;         // send slots per track at most (kMaxSendsPerTrack)
    static constexpr int kBuses = 16;                 // return buses at most (kMaxReturnBuses)
    static constexpr float kWheelPx = 36.0f;
    static constexpr std::size_t kMaxNameBytes = 31;
    static constexpr std::size_t kMaxNumberBytes = 10;
    static constexpr int kMaxTranspose = 48;   // semitones either way (same as the engine's limit)
    static constexpr float kPanSnap = 0.03f;   // a pan this close to the middle snaps to it

    // Where everything sits for a body rectangle. `audioClip` decides where the buttons go.
    // What decides the layout: which sections are open and what the clip section holds.
    struct Mode {
        bool hasTrack{false};
        bool midi{false};        // the selected track is a MIDI track: the TRACK tab also has its synth
        bool hasClip{false};
        bool audioClip{false};
        int sendSlots{4};
        bool addSendOk{false};   // below the limit of send slots / return buses
        bool addBusOk{false};
        int tab{0};
        bool fxAvailable{false};
        bool fxAddOk{false};
        bool fxPicking{false};
        int pickCount{0};   // rows of the plugin list (matches shown)
        int pickTotal{0};   // all matches of the search text
        std::array<int, kMaxPick> pickIdx{};   // row -> index in InspectorView::fxPlugins
        std::array<int, InspectorView::kFxSlots> fxParams{};   // per slot: how many settings, -1 = empty slot
        std::array<bool, InspectorView::kFxSlots> fxUp{}, fxDown{};   // per slot: another effect before / after it
        std::array<bool, InspectorView::kFxSlots> fxGui{};     // per slot: a plugin window button under the name
        std::array<bool, InspectorView::kFxSlots> fxSc{};      // per slot: a sidechain button
    };
    [[nodiscard]] static Mode modeOf(const InspectorState& s) noexcept;

    struct Geo {
        float bottom{0.0f};                // where the content ends (pad included)
        RectPx noTrack{};                  // the "No track selected." line
        std::array<RectPx, kSectionCount> tab{};   // the tab buttons
        RectPx noSends{};
        RectPx fxTarget{}, noFx{}, fxAddPlugin{}, pickHint{}, pickFilter{}, pickCancel{};
        std::array<RectPx, kMaxPick> pick{};
        std::array<RectPx, 2> fxAdd{};   // "+ Delay", "+ Filter"
        struct FxRow {
            RectPx on{}, name{}, up{}, down{}, remove{}, open{}, sidechain{};
            std::array<RectPx, 4> param{};
        };
        std::array<FxRow, InspectorView::kFxSlots> fx{};
        struct SendRow {
            RectPx on{}, bus{}, pre{}, level{};
        };
        std::array<SendRow, 16> send{};
        RectPx addSend{}, addBus{};        // "+ Send" and "+ Bus" (both stay in place; one is greyed out at its limit)
        RectPx name{}, type{}, vol{}, pan{}, mute{}, solo{}, clipName{}, clipInfo{};
        RectPx inputTitle{};                    // the "Input" caption
        std::array<RectPx, 3> audioIn{};        // audio track: both / left / right buttons
        RectPx audioDevice{};                   // audio track: the input device button
        RectPx monitor{};                       // audio track: the Monitor button
        RectPx offDown{}, offValue{}, offUp{};  // audio track: [-] [Offset: auto (23 ms)] [+]
        RectPx midiSource{};                    // MIDI track: the source button (all inputs / keyboard / a controller)
        RectPx chDown{}, chValue{}, chUp{};     // MIDI track: [-] [Channel: all] [+]
        RectPx synthTitle{};                    // MIDI track: the "Synth" caption
        std::array<RectPx, 4> synthWave{};      // sine, saw, square, triangle buttons
        std::array<RectPx, 4> synthAdsr{};      // attack, decay, sustain, release sliders
        std::array<RectPx, 9> swatch{};
        RectPx clipGain{};                 // audio clip: the gain slider
        std::array<RectPx, 4> field{};     // start, length, fade in, fade out
        RectPx transDown{}, transValue{}, transUp{};   // MIDI clip: [-] [+3 st] [+]
        RectPx btnA{}, btnB{};             // MIDI: Make unique, Duplicate. Audio: Duplicate (btnA)
    };
    // A rectangle of a tab that is not open (or of something missing) is empty: nothing hits it.
    [[nodiscard]] static Geo geo(RectPx body, const Mode& m, float scrollY = 0.0f) noexcept;
    // Height of everything, so the panel knows how far it can scroll.
    [[nodiscard]] static float contentHeight(RectPx body, const Mode& m) noexcept;
    [[nodiscard]] static float maxScroll(RectPx body, const Mode& m) noexcept;

    // Text shown in a number box.
    [[nodiscard]] static std::string numberText(double seconds);
    [[nodiscard]] static std::string panText(float pan);

    // The clip gain slider works in dB: its left end is silence, then -60 dB up to +12 dB (x4).
    // 0 dB sits at about five sixths of the way, and the slider snaps to it.
    [[nodiscard]] static float gainToPos(float gain) noexcept;
    [[nodiscard]] static float posToGain(float pos) noexcept;
    [[nodiscard]] static std::string gainText(float gain);

    // The synth's envelope sliders (index 0 attack, 1 decay, 2 sustain, 3 release): slider position 0..1 <-> value.
    // Attack, decay and release are logarithmic (0.5 ms .. 5 / 5 / 10 s), sustain is linear.
    [[nodiscard]] static float synthPosToValue(int idx, float pos) noexcept;
    [[nodiscard]] static float synthValueToPos(int idx, float value) noexcept;
    [[nodiscard]] static float synthDefault(int idx) noexcept;
    [[nodiscard]] static std::string synthText(int idx, float value);

    static void beginEdit(InspectorState& s, int field) noexcept;

    // `mouse` drives clicks (it can be blanked while another panel is in front); `rawMouse` follows a
    // drag that left the panel and carries the typed keys. `body` is empty when the panel is hidden.
    static void update(InspectorState& s, const MouseInputState& mouse, const MouseInputState& rawMouse,
                       float dtSec, RectPx body) noexcept;

    void render(QuadBatch& batch, const InspectorState& s, const FontAtlas& font, std::vector<GlyphQuadPx>& glyphScratch,
                RectPx body, int viewportW, int viewportH, ScissorGuard::GlEnableFn glEnableFn,
                ScissorGuard::GlDisableFn glDisableFn, ScissorGuard::GlScissorFn glScissorFn) const noexcept;
};

} // namespace aura::ui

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

    bool hasClip{false};
    int clip{-1};
    bool clipMidi{false};
    std::string clipName;          // MIDI: the pattern's name. Audio: the file's name.
    std::string clipInfo;          // MIDI: "2 bars - used x3". Audio: "stereo 48 kHz"
    int uses{0};                   // MIDI: how many clips play this pattern
    std::array<double, 4> seconds{};   // audio: start, length, fade in, fade out
};

// What the inspector remembers between frames, and what it asks UiMain to do (the *Ready flags
// are set for one frame; UiMain clears them).
struct InspectorState {
    enum Field : int { None = -1, Name = 0, Start = 1, Length = 2, FadeIn = 3, FadeOut = 4 };

    InspectorView view;
    float scrollY{0.0f};   // how far the content is scrolled up (the wheel)

    // The text box being edited (the track name or one of the four numbers).
    int editField{None};
    int editTrack{-1};
    int editClip{-1};
    std::string editText;
    std::size_t editCursor{0}, editAnchor{0};

    // A slider being dragged: 0 none, 1 volume, 2 pan.
    int drag{0};
    int dragTrack{-1};

    bool gainReady{false};
    float newGain{1.0f};
    bool panReady{false};
    float newPan{0.0f};
    bool muteReady{false};
    bool soloReady{false};
    bool renameReady{false};
    std::string renameText;
    bool colourReady{false};
    std::uint8_t newColour{0};
    bool uniqueReady{false};
    bool duplicateReady{false};
    bool fieldReady{false};     // a number was typed: `fieldIndex` is Start..FadeOut, `fieldSeconds` its value
    int fieldIndex{0};
    double fieldSeconds{0.0};
};

// The right panel: TRACK (name, colour, volume, pan, mute, solo) and CLIP (the selected clip).
class InspectorWidget {
public:
    static constexpr float kPad = 8.0f;
    static constexpr float kLabelW = 62.0f;
    static constexpr float kHeadH = 18.0f;
    static constexpr float kBoxH = 20.0f;
    static constexpr float kBtnH = 22.0f;
    static constexpr float kSwatch = 16.0f;
    static constexpr float kMinBodyW = 150.0f;
    static constexpr float kScrollbarW = 4.0f;
    static constexpr float kWheelPx = 36.0f;
    static constexpr std::size_t kMaxNameBytes = 31;
    static constexpr std::size_t kMaxNumberBytes = 10;
    static constexpr float kPanSnap = 0.03f;   // a pan this close to the middle snaps to it

    // Where everything sits for a body rectangle. `audioClip` decides where the buttons go.
    struct Geo {
        RectPx trackHead{}, name{}, type{}, vol{}, pan{}, mute{}, solo{}, clipHead{}, clipName{}, clipInfo{};
        std::array<RectPx, 9> swatch{};
        std::array<RectPx, 4> field{};     // start, length, fade in, fade out
        RectPx btnA{}, btnB{};             // MIDI: Make unique, Duplicate. Audio: Duplicate (btnA)
    };
    [[nodiscard]] static Geo geo(RectPx body, bool audioClip, float scrollY = 0.0f) noexcept;
    // Height of everything, so the panel knows how far it can scroll.
    [[nodiscard]] static float contentHeight(RectPx body, const InspectorView& v) noexcept;
    [[nodiscard]] static float maxScroll(RectPx body, const InspectorView& v) noexcept;

    // Text shown in a number box.
    [[nodiscard]] static std::string numberText(double seconds);
    [[nodiscard]] static std::string panText(float pan);

    static void beginEdit(InspectorState& s, int field) noexcept;

    // `mouse` drives clicks (it can be blanked while another panel is in front); `rawMouse` follows a
    // drag that left the panel and carries the typed keys. `body` is empty when the panel is hidden.
    static void update(InspectorState& s, const MouseInputState& mouse, const MouseInputState& rawMouse,
                       RectPx body) noexcept;

    void render(QuadBatch& batch, const InspectorState& s, const FontAtlas& font, std::vector<GlyphQuadPx>& glyphScratch,
                RectPx body, int viewportW, int viewportH, ScissorGuard::GlEnableFn glEnableFn,
                ScissorGuard::GlDisableFn glDisableFn, ScissorGuard::GlScissorFn glScissorFn) const noexcept;
};

} // namespace aura::ui

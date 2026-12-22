#pragma once

#include <array>
#include <cstddef>

namespace aura::ui {

    struct ColorRgb {
        float r;
        float g;
        float b;
    };

    namespace theme {

        // Layout metrics ported from AuraUi.cpp (pixels).
        inline constexpr float kPad          = 6.0f;
        inline constexpr float kTopBarH      = 48.0f;
        inline constexpr float kTrackHeadW   = 156.0f;
        inline constexpr float kTitleH       = 22.0f;
        inline constexpr float kRulerH       = 24.0f;
        inline constexpr float kLaneH        = 54.0f;
        inline constexpr float kBeatPx       = 20.0f;
        inline constexpr int   kBeats        = 128;
        inline constexpr float kStripW       = 104.0f;
        inline constexpr float kMasterW      = 96.0f;

        // ---- Colours ---------------------------------------------------------------------------
        // Runtime values: setTheme() rewrites them all, so every widget that reads theme::kInk and
        // friends follows the chosen theme. UI thread only (the audio thread never draws).
        enum class ThemeId { Paper = 0, Dark = 1, Blueprint = 2 };
        inline constexpr int kThemeCount = 3;

        inline ColorRgb kInk;      // text, outlines, filled-in buttons
        inline ColorRgb kSoft;     // quiet lines, shadows
        inline ColorRgb kGrid;     // grid lines, hover fill
        inline ColorRgb kPaper;    // surfaces
        inline ColorRgb kShade;    // secondary text
        inline ColorRgb kLoud;     // the accent (record, warnings)
        inline ColorRgb kPlayhead; // the timeline playhead: amber-orange
        inline ColorRgb kSelTint;  // selected range
        inline ColorRgb kLoopTint; // loop on
        inline ColorRgb kBar;      // transport bar background
        inline ColorRgb kClear;    // window clear colour (behind everything)
        inline ColorRgb kHeadSel;  // selected track header
        inline ColorRgb kHeaderIdle;      // collapsed panel header
        inline ColorRgb kScrollTrack;
        inline ColorRgb kScrollGrab;
        inline ColorRgb kScrollGrabActive;
        inline ColorRgb kBlackRow;     // piano roll: black key rows
        inline ColorRgb kSubLine;      // piano roll: sub-beat lines
        inline ColorRgb kOutsideClip;  // piano roll: grid outside the open clip
        inline std::array<ColorRgb, 9> kTrackColours;   // index 0 = none (not drawn)

        namespace detail {
            constexpr ColorRgb rgb(float r, float g, float b) { return {r / 255.0f, g / 255.0f, b / 255.0f}; }
            constexpr ColorRgb mix(ColorRgb a, ColorRgb b, float t) {
                return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
            }
            // The base track colours, as in the Paper theme.
            inline constexpr std::array<ColorRgb, 9> kBaseTracks{{
                {0.0f, 0.0f, 0.0f},
                rgb(226, 120, 110), rgb(232, 160, 90), rgb(225, 200, 100), rgb(130, 190, 120),
                rgb(100, 185, 180), rgb(110, 150, 215), rgb(165, 130, 205), rgb(222, 135, 180)}};
        } // namespace detail

        inline ThemeId gCurrentTheme = ThemeId::Paper;

        inline const char* themeName(ThemeId id) noexcept {
            switch (id) {
                case ThemeId::Dark: return "Dark";
                case ThemeId::Blueprint: return "Blueprint";
                default: return "Paper";
            }
        }

        inline void setTheme(ThemeId id) noexcept {
            using detail::rgb;
            using detail::mix;
            gCurrentTheme = id;
            if (id == ThemeId::Dark || id == ThemeId::Blueprint) {
                const bool dark = (id == ThemeId::Dark);
                kInk   = dark ? rgb(226, 229, 233) : rgb(200, 225, 255);
                kSoft  = dark ? rgb(110, 116, 126) : rgb(110, 150, 200);
                kGrid  = dark ? rgb(56, 60, 67)    : rgb(24, 62, 112);
                kPaper = dark ? rgb(28, 30, 34)    : rgb(14, 42, 82);
                kShade = dark ? rgb(150, 156, 166) : rgb(120, 160, 210);
                kLoud  = dark ? rgb(235, 95, 80)   : rgb(255, 214, 90);
                // Everything else is a blend of the six, so a new theme needs only the six.
                kPlayhead  = dark ? rgb(255, 150, 50) : rgb(255, 150, 40);
                kSelTint   = mix(kPaper, kGrid, 0.55f);
                kLoopTint  = mix(kPaper, kGrid, 0.85f);
                kBar       = mix(kPaper, kGrid, 0.25f);
                kClear     = mix(kPaper, kGrid, 0.0f);
                kHeadSel   = mix(kPaper, kGrid, 0.60f);
                kHeaderIdle = mix(kPaper, kGrid, 0.80f);
                kScrollTrack = mix(kPaper, kGrid, 0.30f);
                kScrollGrab = mix(kGrid, kSoft, 0.55f);
                kScrollGrabActive = mix(kGrid, kSoft, 1.0f);
                kBlackRow = mix(kPaper, kGrid, 0.45f);
                kSubLine = mix(kPaper, kGrid, 0.35f);
                kOutsideClip = mix(kPaper, kGrid, 0.15f);
                // Track colours: darker, and pulled toward the theme, so ink text stays readable.
                const ColorRgb dim = dark ? rgb(0, 0, 0) : rgb(14, 42, 82);
                for (std::size_t i = 1; i < kTrackColours.size(); ++i) {
                    kTrackColours[i] = mix(detail::kBaseTracks[i], dim, dark ? 0.45f : 0.50f);
                }
                kTrackColours[0] = {0.0f, 0.0f, 0.0f};
                return;
            }
            // Paper: the original palette, ported from AuraUi.cpp.
            kInk   = rgb(40, 40, 40);
            kSoft  = rgb(150, 150, 148);
            kGrid  = rgb(205, 205, 202);
            kPaper = rgb(248, 248, 246);
            kShade = rgb(120, 120, 118);
            kLoud  = rgb(190, 60, 50);
            kPlayhead  = rgb(230, 120, 30);
            kSelTint   = rgb(232, 232, 227);
            kLoopTint  = rgb(217, 217, 209);
            kBar       = {0.97f, 0.97f, 0.96f};
            kClear     = {0.96f, 0.96f, 0.95f};
            kHeadSel   = rgb(233, 233, 230);
            kHeaderIdle = {0.86f, 0.86f, 0.85f};
            kScrollTrack = {0.98f, 0.98f, 0.98f};
            kScrollGrab = {0.75f, 0.75f, 0.75f};
            kScrollGrabActive = {0.49f, 0.49f, 0.49f};
            kBlackRow = {0.925f, 0.925f, 0.918f};
            kSubLine = {0.915f, 0.915f, 0.91f};
            kOutsideClip = {0.875f, 0.875f, 0.868f};
            kTrackColours = detail::kBaseTracks;
        }

        // Values before main() runs (static initialisers, tests) are the Paper ones.
        inline const bool kThemeInit = (setTheme(ThemeId::Paper), true);

    } // namespace theme
} // namespace aura::ui

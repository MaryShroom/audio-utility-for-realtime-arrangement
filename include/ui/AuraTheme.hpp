#pragma once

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

        // Palette ported from AuraUi.cpp (IM_COL32 values normalized to 0.0f..1.0f).
        inline constexpr ColorRgb kInk   {40.0f / 255.0f,  40.0f / 255.0f,  40.0f / 255.0f};
        inline constexpr ColorRgb kSoft  {150.0f / 255.0f, 150.0f / 255.0f, 148.0f / 255.0f};
        inline constexpr ColorRgb kGrid  {205.0f / 255.0f, 205.0f / 255.0f, 202.0f / 255.0f};
        inline constexpr ColorRgb kPaper {248.0f / 255.0f, 248.0f / 255.0f, 246.0f / 255.0f};
        inline constexpr ColorRgb kShade {120.0f / 255.0f, 120.0f / 255.0f, 118.0f / 255.0f};
        inline constexpr ColorRgb kLoud  {190.0f / 255.0f, 60.0f / 255.0f,  50.0f / 255.0f};
        inline constexpr ColorRgb kSelTint  {232.0f / 255.0f, 232.0f / 255.0f, 227.0f / 255.0f};  // selected range
        inline constexpr ColorRgb kLoopTint {217.0f / 255.0f, 217.0f / 255.0f, 209.0f / 255.0f};  // loop on

    } // namespace theme
} // namespace aura::ui

#pragma once

#include "ui/AuraTheme.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace aura::ui {

// Track colours. A track stores an index into this list; 0 means "no colour".
// Soft tones, so the ink text on top of them stays readable.
inline constexpr std::size_t kTrackColourCount = 9;

inline constexpr std::array<const char*, kTrackColourCount> kTrackColourNames{
    "None", "Red", "Orange", "Yellow", "Green", "Teal", "Blue", "Purple", "Pink"};

inline constexpr std::array<ColorRgb, kTrackColourCount> kTrackColours{{
    {0.0f, 0.0f, 0.0f},   // None (not drawn)
    {226.0f / 255.0f, 120.0f / 255.0f, 110.0f / 255.0f},
    {232.0f / 255.0f, 160.0f / 255.0f,  90.0f / 255.0f},
    {225.0f / 255.0f, 200.0f / 255.0f, 100.0f / 255.0f},
    {130.0f / 255.0f, 190.0f / 255.0f, 120.0f / 255.0f},
    {100.0f / 255.0f, 185.0f / 255.0f, 180.0f / 255.0f},
    {110.0f / 255.0f, 150.0f / 255.0f, 215.0f / 255.0f},
    {165.0f / 255.0f, 130.0f / 255.0f, 205.0f / 255.0f},
    {222.0f / 255.0f, 135.0f / 255.0f, 180.0f / 255.0f},
}};

} // namespace aura::ui

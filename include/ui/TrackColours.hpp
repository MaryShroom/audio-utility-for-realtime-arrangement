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

// The colours themselves are theme::kTrackColours (they change with the theme).
inline const std::array<ColorRgb, kTrackColourCount>& kTrackColours = theme::kTrackColours;

} // namespace aura::ui

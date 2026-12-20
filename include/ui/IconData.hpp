#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace aura::ui {

enum class IconId : std::uint16_t {
    Play = 0,
    Stop,
    Record,
    Pause,
    Loop,
    Metronome,
    FloatOut,   // pop a panel out of the layout
    DockIn,     // put a floating panel back
    PopOut,     // send a panel to its own OS window (same drawing as FloatOut until the designer picks one)
    Count
};

enum class PathOp : std::uint8_t {
    MoveTo,
    LineTo,
    QuadTo,
    CubicTo,
    Close
};

struct PathCmd {
    PathOp op{PathOp::MoveTo};
    float x1{0.0f}, y1{0.0f};
    float x2{0.0f}, y2{0.0f};
    float x3{0.0f}, y3{0.0f};
};

enum class FillRule : std::uint8_t {
    NonZero,
    EvenOdd
};

struct IconVectorDef {
    std::span<const PathCmd> commands;
    FillRule fillRule{FillRule::NonZero};
};

namespace icon_paths {

// Normalized [0..1] from viewBox="0 0 24 24"
inline constexpr PathCmd kPlay[] = {
    {PathOp::MoveTo, 8.0f / 24.0f,  5.0f / 24.0f},
    {PathOp::LineTo, 8.0f / 24.0f, 19.0f / 24.0f},
    {PathOp::LineTo, 19.0f / 24.0f, 12.0f / 24.0f},
    {PathOp::Close},
};

inline constexpr PathCmd kStop[] = {
    {PathOp::MoveTo, 6.0f / 24.0f,  6.0f / 24.0f},
    {PathOp::LineTo, 18.0f / 24.0f, 6.0f / 24.0f},
    {PathOp::LineTo, 18.0f / 24.0f, 18.0f / 24.0f},
    {PathOp::LineTo, 6.0f / 24.0f,  18.0f / 24.0f},
    {PathOp::Close},
};

inline constexpr PathCmd kRecord[] = {
    // 4-segment cubic Bezier circle centered at (0.5, 0.5), radius 0.2917 (7/24)
    {PathOp::MoveTo, 0.7917f, 0.5000f},
    {PathOp::CubicTo, 0.7917f, 0.6611f, 0.6611f, 0.7917f, 0.5000f, 0.7917f},
    {PathOp::CubicTo, 0.3389f, 0.7917f, 0.2083f, 0.6611f, 0.2083f, 0.5000f},
    {PathOp::CubicTo, 0.2083f, 0.3389f, 0.3389f, 0.2083f, 0.5000f, 0.2083f},
    {PathOp::CubicTo, 0.6611f, 0.2083f, 0.7917f, 0.3389f, 0.7917f, 0.5000f},
    {PathOp::Close},
};

inline constexpr PathCmd kPause[] = {
    {PathOp::MoveTo, 6.0f / 24.0f,  5.0f / 24.0f},
    {PathOp::LineTo, 10.0f / 24.0f, 5.0f / 24.0f},
    {PathOp::LineTo, 10.0f / 24.0f, 19.0f / 24.0f},
    {PathOp::LineTo, 6.0f / 24.0f,  19.0f / 24.0f},
    {PathOp::Close},
    {PathOp::MoveTo, 14.0f / 24.0f, 5.0f / 24.0f},
    {PathOp::LineTo, 18.0f / 24.0f, 5.0f / 24.0f},
    {PathOp::LineTo, 18.0f / 24.0f, 19.0f / 24.0f},
    {PathOp::LineTo, 14.0f / 24.0f, 19.0f / 24.0f},
    {PathOp::Close},
};

// Two arrows chasing each other. Drawn on a 16 px grid (1 unit = 1 px at the baked size of 16) with
// 2 px strokes, so the lines are solid, not grey. Every piece runs the same way round, so the
// pieces add up under the non-zero rule where they touch.
inline constexpr PathCmd kLoop[] = {
    // top bar, then its arrow head (pointing right)
    {PathOp::MoveTo,  3.0f / 16.0f,  3.0f / 16.0f},
    {PathOp::LineTo, 11.0f / 16.0f,  3.0f / 16.0f},
    {PathOp::LineTo, 11.0f / 16.0f,  5.0f / 16.0f},
    {PathOp::LineTo,  3.0f / 16.0f,  5.0f / 16.0f},
    {PathOp::Close},
    {PathOp::MoveTo, 10.0f / 16.0f,  1.0f / 16.0f},
    {PathOp::LineTo, 14.0f / 16.0f,  4.0f / 16.0f},
    {PathOp::LineTo, 10.0f / 16.0f,  7.0f / 16.0f},
    {PathOp::Close},
    // left side going up to the top bar
    {PathOp::MoveTo,  2.0f / 16.0f,  3.0f / 16.0f},
    {PathOp::LineTo,  4.0f / 16.0f,  3.0f / 16.0f},
    {PathOp::LineTo,  4.0f / 16.0f,  9.0f / 16.0f},
    {PathOp::LineTo,  2.0f / 16.0f,  9.0f / 16.0f},
    {PathOp::Close},
    // bottom bar, then its arrow head (pointing left)
    {PathOp::MoveTo,  5.0f / 16.0f, 11.0f / 16.0f},
    {PathOp::LineTo, 13.0f / 16.0f, 11.0f / 16.0f},
    {PathOp::LineTo, 13.0f / 16.0f, 13.0f / 16.0f},
    {PathOp::LineTo,  5.0f / 16.0f, 13.0f / 16.0f},
    {PathOp::Close},
    {PathOp::MoveTo,  6.0f / 16.0f,  9.0f / 16.0f},
    {PathOp::LineTo,  6.0f / 16.0f, 15.0f / 16.0f},
    {PathOp::LineTo,  2.0f / 16.0f, 12.0f / 16.0f},
    {PathOp::Close},
    // right side coming down from the top arrow
    {PathOp::MoveTo, 12.0f / 16.0f,  7.0f / 16.0f},
    {PathOp::LineTo, 14.0f / 16.0f,  7.0f / 16.0f},
    {PathOp::LineTo, 14.0f / 16.0f, 13.0f / 16.0f},
    {PathOp::LineTo, 12.0f / 16.0f, 13.0f / 16.0f},
    {PathOp::Close},
};

inline constexpr PathCmd kMetronome[] = {
    {PathOp::MoveTo, 12.0f / 24.0f, 3.0f / 24.0f},
    {PathOp::LineTo, 18.0f / 24.0f, 20.0f / 24.0f},
    {PathOp::LineTo, 6.0f / 24.0f,  20.0f / 24.0f},
    {PathOp::Close},
    {PathOp::MoveTo, 12.0f / 24.0f, 6.5f / 24.0f},
    {PathOp::LineTo, 8.8f / 24.0f,  17.5f / 24.0f},
    {PathOp::LineTo, 15.2f / 24.0f, 17.5f / 24.0f},
    {PathOp::Close},
};

// A window with a gap in its top right corner, and an arrow leaving through the gap.
inline constexpr PathCmd kFloatOut[] = {
    // the window: an open frame (one outline, no hole)
    {PathOp::MoveTo,  3.0f / 24.0f,  8.0f / 24.0f},
    {PathOp::LineTo, 10.0f / 24.0f,  8.0f / 24.0f},
    {PathOp::LineTo, 10.0f / 24.0f, 10.0f / 24.0f},
    {PathOp::LineTo,  5.0f / 24.0f, 10.0f / 24.0f},
    {PathOp::LineTo,  5.0f / 24.0f, 19.0f / 24.0f},
    {PathOp::LineTo, 15.0f / 24.0f, 19.0f / 24.0f},
    {PathOp::LineTo, 15.0f / 24.0f, 14.0f / 24.0f},
    {PathOp::LineTo, 17.0f / 24.0f, 14.0f / 24.0f},
    {PathOp::LineTo, 17.0f / 24.0f, 21.0f / 24.0f},
    {PathOp::LineTo,  3.0f / 24.0f, 21.0f / 24.0f},
    {PathOp::Close},
    // the arrow, pointing up and to the right
    {PathOp::MoveTo, 14.0f / 24.0f,  3.0f / 24.0f},
    {PathOp::LineTo, 21.0f / 24.0f,  3.0f / 24.0f},
    {PathOp::LineTo, 21.0f / 24.0f, 10.0f / 24.0f},
    {PathOp::LineTo, 18.2f / 24.0f,  7.2f / 24.0f},
    {PathOp::LineTo, 12.5f / 24.0f, 12.9f / 24.0f},
    {PathOp::LineTo, 11.1f / 24.0f, 11.5f / 24.0f},
    {PathOp::LineTo, 16.8f / 24.0f,  5.8f / 24.0f},
    {PathOp::Close},
};

// A window frame with a solid strip along its bottom edge: the panel sits at the bottom again.
// Even-odd: the outer box, the hole inside it, and the strip drawn inside the hole.
inline constexpr PathCmd kDockIn[] = {
    {PathOp::MoveTo,  3.0f / 24.0f,  4.0f / 24.0f},
    {PathOp::LineTo, 21.0f / 24.0f,  4.0f / 24.0f},
    {PathOp::LineTo, 21.0f / 24.0f, 20.0f / 24.0f},
    {PathOp::LineTo,  3.0f / 24.0f, 20.0f / 24.0f},
    {PathOp::Close},
    {PathOp::MoveTo,  5.0f / 24.0f,  6.0f / 24.0f},
    {PathOp::LineTo, 19.0f / 24.0f,  6.0f / 24.0f},
    {PathOp::LineTo, 19.0f / 24.0f, 18.0f / 24.0f},
    {PathOp::LineTo,  5.0f / 24.0f, 18.0f / 24.0f},
    {PathOp::Close},
    {PathOp::MoveTo,  5.0f / 24.0f, 13.0f / 24.0f},
    {PathOp::LineTo, 19.0f / 24.0f, 13.0f / 24.0f},
    {PathOp::LineTo, 19.0f / 24.0f, 18.0f / 24.0f},
    {PathOp::LineTo,  5.0f / 24.0f, 18.0f / 24.0f},
    {PathOp::Close},
};

} // namespace icon_paths

[[nodiscard]] constexpr IconVectorDef getIconDef(IconId id) noexcept {
    switch (id) {
        case IconId::Play:      return {icon_paths::kPlay, FillRule::NonZero};
        case IconId::Stop:      return {icon_paths::kStop, FillRule::NonZero};
        case IconId::Record:    return {icon_paths::kRecord, FillRule::NonZero};
        case IconId::Pause:     return {icon_paths::kPause, FillRule::NonZero};
        case IconId::Loop:      return {icon_paths::kLoop, FillRule::NonZero};
        case IconId::Metronome: return {icon_paths::kMetronome, FillRule::EvenOdd};
        case IconId::FloatOut:  return {icon_paths::kFloatOut, FillRule::NonZero};
        case IconId::DockIn:    return {icon_paths::kDockIn, FillRule::EvenOdd};
        case IconId::PopOut:    return {icon_paths::kFloatOut, FillRule::NonZero};
        case IconId::Count:     break;
    }
    return {};
}

} // namespace aura::ui

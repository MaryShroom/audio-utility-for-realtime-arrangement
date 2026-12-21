#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace aura::ui {

enum class IconId : std::uint16_t {
    Record = 0,
    Loop,
    FloatOut,   // pop a panel out of the layout (in-app floating panel)
    DockIn,     // put a floating panel back
    PopOut,     // move a panel into its own OS window
    Folder,
    FolderOpen,
    Wav,        // an audio file
    Aura,       // a project file
    TriRight,   // folder is closed: click to open
    TriDown,    // folder is open
    Close,
    Plus,
    Save,
    Delete,
    Pin,        // keep a window on top (a thumbtack)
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

// Helpers for icons drawn on the 16 px grid: x and y are whole pixels of the 16 px baked icon, so
// edges land on pixel borders and stay sharp. Shapes that must not leave a hole run the same way
// round (clockwise on screen) and use NonZero; shapes with holes use EvenOdd.
constexpr PathCmd mv(float x, float y) noexcept { return {PathOp::MoveTo, x / 16.0f, y / 16.0f}; }
constexpr PathCmd ln(float x, float y) noexcept { return {PathOp::LineTo, x / 16.0f, y / 16.0f}; }
constexpr PathCmd cl() noexcept { return {PathOp::Close}; }

// Normalized [0..1] from viewBox="0 0 24 24"
inline constexpr PathCmd kRecord[] = {
    // 4-segment cubic Bezier circle centered at (0.5, 0.5), radius 0.2917 (7/24)
    {PathOp::MoveTo, 0.7917f, 0.5000f},
    {PathOp::CubicTo, 0.7917f, 0.6611f, 0.6611f, 0.7917f, 0.5000f, 0.7917f},
    {PathOp::CubicTo, 0.3389f, 0.7917f, 0.2083f, 0.6611f, 0.2083f, 0.5000f},
    {PathOp::CubicTo, 0.2083f, 0.3389f, 0.3389f, 0.2083f, 0.5000f, 0.2083f},
    {PathOp::CubicTo, 0.6611f, 0.2083f, 0.7917f, 0.3389f, 0.7917f, 0.5000f},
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

// A window in front of a second one: the panel gets its own OS window.
// EvenOdd: front frame (outer + inner hole) and an L-shaped piece of the window behind it.
inline constexpr PathCmd kPopOut[] = {
    mv(1, 6), ln(11, 6), ln(11, 15), ln(1, 15), cl(),
    mv(3, 9), ln(9, 9), ln(9, 13), ln(3, 13), cl(),
    mv(4, 1), ln(15, 1), ln(15, 10), ln(13, 10), ln(13, 3), ln(4, 3), cl(),
};

// Closed folder: one solid shape with a tab on the left.
inline constexpr PathCmd kFolder[] = {
    mv(1, 3), ln(6, 3), ln(8, 5), ln(15, 5), ln(15, 13), ln(1, 13), cl(),
};

// Open folder: the back (a band with the tab) and the front flap leaning right, a 1 px gap between.
inline constexpr PathCmd kFolderOpen[] = {
    mv(1, 3), ln(6, 3), ln(8, 5), ln(13, 5), ln(13, 7), ln(1, 7), cl(),
    mv(4, 8), ln(15, 8), ln(12, 13), ln(1, 13), cl(),
};

// A page with the top right corner cut off. EvenOdd: the page, then holes cut out of it.
// Wav: four bars of different heights (a waveform).
inline constexpr PathCmd kWav[] = {
    mv(3, 1), ln(11, 1), ln(14, 4), ln(14, 15), ln(3, 15), cl(),
    mv(5, 8),  ln(6, 8),  ln(6, 12), ln(5, 12), cl(),
    mv(7, 6),  ln(8, 6),  ln(8, 13), ln(7, 13), cl(),
    mv(9, 9),  ln(10, 9), ln(10, 11), ln(9, 11), cl(),
    mv(11, 7), ln(12, 7), ln(12, 12), ln(11, 12), cl(),
};

// Project file: the same page with two bars of different length and offset (clips on a timeline).
inline constexpr PathCmd kAura[] = {
    mv(3, 1), ln(11, 1), ln(14, 4), ln(14, 15), ln(3, 15), cl(),
    mv(5, 6),  ln(10, 6),  ln(10, 8),  ln(5, 8),  cl(),
    mv(7, 10), ln(12, 10), ln(12, 12), ln(7, 12), cl(),
};

// Small solid triangles: the open / closed mark in front of a folder.
inline constexpr PathCmd kTriRight[] = {
    mv(5, 3), ln(12, 8), ln(5, 13), cl(),
};

inline constexpr PathCmd kTriDown[] = {
    mv(3, 5), ln(13, 5), ln(8, 12), cl(),
};

// Two diagonal bars, 2 px wide (corners are the bar's centre line +/- 0.707 px). Same winding, NonZero.
inline constexpr PathCmd kClose[] = {
    mv(3.707f, 2.293f), ln(13.707f, 12.293f), ln(12.293f, 13.707f), ln(2.293f, 3.707f), cl(),
    mv(13.707f, 3.707f), ln(3.707f, 13.707f), ln(2.293f, 12.293f), ln(12.293f, 2.293f), cl(),
};

inline constexpr PathCmd kPlus[] = {
    mv(2, 7), ln(14, 7), ln(14, 9), ln(2, 9), cl(),
    mv(7, 2), ln(9, 2), ln(9, 14), ln(7, 14), cl(),
};

// Floppy disk. EvenOdd: the body, the shutter window at the top, the label window at the bottom.
inline constexpr PathCmd kSave[] = {
    mv(2, 1), ln(12, 1), ln(14, 3), ln(14, 15), ln(2, 15), cl(),
    mv(5, 2), ln(11, 2), ln(11, 6), ln(5, 6), cl(),
    mv(4, 9), ln(12, 9), ln(12, 14), ln(4, 14), cl(),
};

// Bin. EvenOdd: handle, lid, body with two slits cut out of it.
inline constexpr PathCmd kDelete[] = {
    mv(6, 1), ln(10, 1), ln(10, 3), ln(6, 3), cl(),
    mv(2, 3), ln(14, 3), ln(14, 5), ln(2, 5), cl(),
    mv(3, 6), ln(13, 6), ln(12, 15), ln(4, 15), cl(),
    mv(6, 8), ln(7, 8), ln(7, 13), ln(6, 13), cl(),
    mv(9, 8), ln(10, 8), ln(10, 13), ln(9, 13), cl(),
};

// Thumbtack: cap, stem, flange and needle, all running the same way round (NonZero).
inline constexpr PathCmd kPin[] = {
    mv(5, 1), ln(11, 1), ln(11, 3), ln(5, 3), cl(),
    mv(6, 3), ln(10, 3), ln(10, 8), ln(6, 8), cl(),
    mv(3, 8), ln(13, 8), ln(13, 10), ln(3, 10), cl(),
    mv(7, 10), ln(9, 10), ln(9, 13), ln(8, 15), ln(7, 13), cl(),
};

} // namespace icon_paths

[[nodiscard]] constexpr IconVectorDef getIconDef(IconId id) noexcept {
    switch (id) {
        case IconId::Record:     return {icon_paths::kRecord, FillRule::NonZero};
        case IconId::Loop:       return {icon_paths::kLoop, FillRule::NonZero};
        case IconId::FloatOut:   return {icon_paths::kFloatOut, FillRule::NonZero};
        case IconId::DockIn:     return {icon_paths::kDockIn, FillRule::EvenOdd};
        case IconId::PopOut:     return {icon_paths::kPopOut, FillRule::EvenOdd};
        case IconId::Folder:     return {icon_paths::kFolder, FillRule::NonZero};
        case IconId::FolderOpen: return {icon_paths::kFolderOpen, FillRule::NonZero};
        case IconId::Wav:        return {icon_paths::kWav, FillRule::EvenOdd};
        case IconId::Aura:       return {icon_paths::kAura, FillRule::EvenOdd};
        case IconId::TriRight:   return {icon_paths::kTriRight, FillRule::NonZero};
        case IconId::TriDown:    return {icon_paths::kTriDown, FillRule::NonZero};
        case IconId::Close:      return {icon_paths::kClose, FillRule::NonZero};
        case IconId::Plus:       return {icon_paths::kPlus, FillRule::NonZero};
        case IconId::Save:       return {icon_paths::kSave, FillRule::EvenOdd};
        case IconId::Delete:     return {icon_paths::kDelete, FillRule::EvenOdd};
        case IconId::Pin:        return {icon_paths::kPin, FillRule::NonZero};
        case IconId::Count:      break;
    }
    return {};
}

} // namespace aura::ui

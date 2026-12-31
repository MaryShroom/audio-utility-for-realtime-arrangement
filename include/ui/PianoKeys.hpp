#pragma once

// The computer keyboard as a piano: four rows, two octaves (and a few keys more).
//
//   number row   :  2 3   5 6 7   9 0        black keys of the upper octave
//   QWERTY row   : Q W E R T Y U I O P       white keys of the upper octave
//   home row     :  S D   G H J              black keys of the lower octave
//   bottom row   : Z X C V B N M             white keys of the lower octave
//
// Keys are found by position (SDL scancode, the USB HID numbers), so other layouts (AZERTY, Dvorak) keep the same shape.
// The index is the number of semitones above the base C (the lowest key, Z).

namespace aura::ui {

inline constexpr int kPianoKeyCount = 29;   // indices 0..28

// SDL scancode -> key index 0..28, or -1 when the key is not a piano key.
[[nodiscard]] constexpr int pianoKeyIndex(int scancode) noexcept {
    switch (scancode) {
        // lower octave
        case 29: return 0;    // Z   C
        case 22: return 1;    // S   C#
        case 27: return 2;    // X   D
        case 7:  return 3;    // D   D#
        case 6:  return 4;    // C   E
        case 25: return 5;    // V   F
        case 10: return 6;    // G   F#
        case 5:  return 7;    // B   G
        case 11: return 8;    // H   G#
        case 17: return 9;    // N   A
        case 13: return 10;   // J   A#
        case 16: return 11;   // M   B
        // upper octave
        case 20: return 12;   // Q   C
        case 31: return 13;   // 2   C#
        case 26: return 14;   // W   D
        case 32: return 15;   // 3   D#
        case 8:  return 16;   // E   E
        case 21: return 17;   // R   F
        case 34: return 18;   // 5   F#
        case 23: return 19;   // T   G
        case 35: return 20;   // 6   G#
        case 28: return 21;   // Y   A
        case 36: return 22;   // 7   A#
        case 24: return 23;   // U   B
        case 12: return 24;   // I   C
        case 38: return 25;   // 9   C#
        case 18: return 26;   // O   D
        case 39: return 27;   // 0   D#
        case 19: return 28;   // P   E
        default: return -1;
    }
}

}  // namespace aura::ui

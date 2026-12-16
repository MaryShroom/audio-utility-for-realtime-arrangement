#pragma once

#include <algorithm>
#include <cstddef>
#include <string>

namespace aura::ui::textedit {

// Small helpers for a one-line text box. Text is UTF-8: `cursor` and `anchor` are byte offsets that
// always sit between two characters, and every step moves over a whole character.
// The selection is the stretch between anchor and cursor (empty when they are equal).

inline bool isContinuation(char c) noexcept {
    return (static_cast<unsigned char>(c) & 0xC0u) == 0x80u;
}

[[nodiscard]] inline bool hasSelection(std::size_t cursor, std::size_t anchor) noexcept {
    return cursor != anchor;
}

[[nodiscard]] inline std::string selectedText(const std::string& s, std::size_t cursor, std::size_t anchor) {
    const std::size_t lo = std::min(cursor, anchor);
    const std::size_t hi = std::max(cursor, anchor);
    return s.substr(lo, hi - lo);
}

inline void selectAll(const std::string& s, std::size_t& cursor, std::size_t& anchor) noexcept {
    anchor = 0;
    cursor = s.size();
}

// Removes the selection, if there is one. Returns true if it did.
inline bool eraseSelection(std::string& s, std::size_t& cursor, std::size_t& anchor) {
    if (cursor == anchor) return false;
    const std::size_t lo = std::min(cursor, anchor);
    const std::size_t hi = std::max(cursor, anchor);
    s.erase(lo, hi - lo);
    cursor = anchor = lo;
    return true;
}

// Types `utf8` over the selection (or at the cursor). Control characters are dropped. The text
// never grows past maxBytes, and a character is never cut in half.
inline void insert(std::string& s, std::size_t& cursor, std::size_t& anchor, const char* utf8,
                   std::size_t maxBytes) {
    eraseSelection(s, cursor, anchor);
    std::string add;
    for (const char* p = utf8; *p != '\0'; ++p) {
        const auto c = static_cast<unsigned char>(*p);
        if (c >= 0x20 && c != 0x7F) add.push_back(*p);
    }
    const std::size_t room = maxBytes > s.size() ? maxBytes - s.size() : 0;
    if (add.size() > room) {
        std::size_t n = room;
        while (n > 0 && isContinuation(add[n])) --n;
        add.resize(n);
    }
    s.insert(cursor, add);
    cursor += add.size();
    anchor = cursor;
}

inline void backspace(std::string& s, std::size_t& cursor, std::size_t& anchor) {
    if (eraseSelection(s, cursor, anchor) || cursor == 0) return;
    std::size_t p = cursor - 1;
    while (p > 0 && isContinuation(s[p])) --p;
    s.erase(p, cursor - p);
    cursor = anchor = p;
}

inline void del(std::string& s, std::size_t& cursor, std::size_t& anchor) {
    if (eraseSelection(s, cursor, anchor) || cursor >= s.size()) return;
    std::size_t e = cursor + 1;
    while (e < s.size() && isContinuation(s[e])) ++e;
    s.erase(cursor, e - cursor);
}

// Arrow keys. With `extend` (Shift) the anchor stays and the selection grows. Without it, a
// selection collapses to its near end, and otherwise the cursor moves one character.
inline void moveLeft(const std::string& s, std::size_t& cursor, std::size_t& anchor, bool extend) noexcept {
    if (!extend && cursor != anchor) { cursor = anchor = std::min(cursor, anchor); return; }
    if (cursor > 0) {
        --cursor;
        while (cursor > 0 && isContinuation(s[cursor])) --cursor;
    }
    if (!extend) anchor = cursor;
}

inline void moveRight(const std::string& s, std::size_t& cursor, std::size_t& anchor, bool extend) noexcept {
    if (!extend && cursor != anchor) { cursor = anchor = std::max(cursor, anchor); return; }
    if (cursor < s.size()) {
        ++cursor;
        while (cursor < s.size() && isContinuation(s[cursor])) ++cursor;
    }
    if (!extend) anchor = cursor;
}

inline void moveHome(std::size_t& cursor, std::size_t& anchor, bool extend) noexcept {
    cursor = 0;
    if (!extend) anchor = cursor;
}

inline void moveEnd(const std::string& s, std::size_t& cursor, std::size_t& anchor, bool extend) noexcept {
    cursor = s.size();
    if (!extend) anchor = cursor;
}

} // namespace aura::ui::textedit

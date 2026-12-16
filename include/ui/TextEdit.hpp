#pragma once

#include <cstddef>
#include <string>

namespace aura::ui::textedit {

// Small helpers for a one-line text box. Text is UTF-8: the cursor is a byte offset that always
// sits between two characters, and every step moves over a whole character.

inline bool isContinuation(char c) noexcept {
    return (static_cast<unsigned char>(c) & 0xC0u) == 0x80u;
}

// Inserts `utf8` at the cursor. Control characters are dropped. The text never grows past
// maxBytes, and a character is never cut in half.
inline void insert(std::string& s, std::size_t& cursor, const char* utf8, std::size_t maxBytes) {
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
}

inline void backspace(std::string& s, std::size_t& cursor) {
    if (cursor == 0) return;
    std::size_t p = cursor - 1;
    while (p > 0 && isContinuation(s[p])) --p;
    s.erase(p, cursor - p);
    cursor = p;
}

inline void del(std::string& s, std::size_t cursor) {
    if (cursor >= s.size()) return;
    std::size_t e = cursor + 1;
    while (e < s.size() && isContinuation(s[e])) ++e;
    s.erase(cursor, e - cursor);
}

inline void left(const std::string& s, std::size_t& cursor) noexcept {
    if (cursor == 0) return;
    --cursor;
    while (cursor > 0 && isContinuation(s[cursor])) --cursor;
}

inline void right(const std::string& s, std::size_t& cursor) noexcept {
    if (cursor >= s.size()) return;
    ++cursor;
    while (cursor < s.size() && isContinuation(s[cursor])) ++cursor;
}

} // namespace aura::ui::textedit

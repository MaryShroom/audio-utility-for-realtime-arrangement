#pragma once

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

namespace aura::ui {

// Breaks `text` into lines no wider than `maxW`, at spaces. A word wider than a line is cut where it
// no longer fits. At most `maxLines` lines come back; if text is left over, the last line ends in "..".
// `measure(const std::string&)` returns the width of a string in pixels (FontAtlas::measureTextWidth).
template <typename MeasureFn>
[[nodiscard]] std::vector<std::string> wrapText(const std::string& text, float maxW, std::size_t maxLines,
                                                MeasureFn&& measure) {
    std::vector<std::string> lines;
    if (maxLines == 0 || text.empty() || !(maxW > 0.0f)) return lines;

    std::string cur;
    bool cut = false;   // text was left over after the last allowed line
    const auto push = [&]() {
        if (lines.size() < maxLines) lines.push_back(std::move(cur));
        else cut = true;
        cur.clear();
    };

    std::size_t i = 0;
    while (i < text.size() && !cut) {
        if (text[i] == ' ') { ++i; continue; }
        std::size_t j = text.find(' ', i);
        if (j == std::string::npos) j = text.size();
        std::string word = text.substr(i, j - i);
        i = j;

        while (!word.empty() && !cut) {
            const std::string joined = cur.empty() ? word : cur + " " + word;
            if (measure(joined) <= maxW) {
                cur = joined;
                word.clear();
            } else if (!cur.empty()) {
                push();   // the word starts the next line
            } else {
                // One word wider than a line: take as many characters as fit (at least one).
                std::size_t n = 1;
                while (n < word.size() && measure(word.substr(0, n + 1)) <= maxW) ++n;
                cur = word.substr(0, n);
                word.erase(0, n);
                push();
            }
        }
    }
    if (!cut && !cur.empty()) push();
    if (cut && !lines.empty()) lines.back() += "..";
    return lines;
}

} // namespace aura::ui

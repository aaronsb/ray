#pragma once
#include <algorithm>
#include <charconv>
#include <string>
#include <vector>

// Text for a terminal: a label, then parts that start at multiples of a cell,
// so they stay in place while they change. A cell of 1 packs them.
namespace columns {

// Always with a point, whatever the language of the desktop.
inline std::string fixed(double v, int digits) {
    char text[64];
    const auto end = std::to_chars(text, text + sizeof(text), v, std::chars_format::fixed, digits);
    return end.ec == std::errc() ? std::string(text, end.ptr) : "-";
}

struct Part {
    std::string text;
    bool warn = false;
    size_t strong = 0; // so many characters at the start stand out
};

// No line is wider than the terminal. What does not fit goes on below.
inline void row(std::vector<std::string>& lines, const std::string& label, const std::vector<Part>& parts, int width, bool color, size_t cell = 16) {
    constexpr size_t indent = 9;
    const size_t most = size_t(std::max(1, width));
    if (parts.empty()) return;
    std::string line;
    size_t used = 0; // columns, without the codes for color
    const auto put = [&](std::string text, const char* code) {
        text.resize(std::min(text.size(), most - used));
        used += text.size();
        line += color && code && !text.empty() ? code + text + "\x1b[0m" : text;
    };
    put(label, "\x1b[36m");
    size_t at = indent;
    for (const auto& p : parts) {
        if (at > indent && at + p.text.size() > most) {
            lines.push_back(std::move(line));
            line.clear(), used = 0, at = indent;
        }
        put(std::string(at - std::min(at, used), ' '), nullptr);
        put(p.text.substr(0, p.strong), "\x1b[1m");
        put(p.text.substr(std::min(p.strong, p.text.size())), p.warn ? "\x1b[33m" : nullptr);
        at += (p.text.size() + 2 + cell - 1) / cell * cell;
    }
    lines.push_back(std::move(line));
}
} // namespace columns

#pragma once
#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

// Just enough of a terminal for tests: text, colors, wiping, and the cursor
// going up. Anything else that is sent counts as strange.
struct Screen {
    size_t width, height, x = 0, y = 0;
    std::vector<std::string> cells;
    bool strange = false, wide = false, cursor = true;
    int up = 0; // lines that the cursor went up
    Screen(size_t w, size_t h) : width(w), height(h), cells(h, std::string(w, ' ')) {}
    void write(const std::string& more) {
        // A code may arrive in two parts.
        const std::string text = rest + more;
        rest.clear();
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '\r') x = 0;
            else if (text[i] == '\n') { // the terminal adds the return
                x = 0;
                if (++y == height) cells.erase(cells.begin()), cells.emplace_back(width, ' '), --y;
            } else if (text[i] == '\x1b') {
                size_t end = i + 2;
                while (end < text.size() && (isdigit(text[end]) || text[end] == '?')) ++end;
                if (end >= text.size()) {
                    rest = text.substr(i);
                    return;
                }
                const bool special = text[i + 2] == '?';
                const int n = std::atoi(text.c_str() + i + 2 + special);
                if (special) {
                    if (n == 25) cursor = text[end] == 'h';
                    else strange = true;
                } else if (text[end] == 'A') up += n, strange |= size_t(n) > y, y -= std::min(y, size_t(n));
                else if (text[end] == 'K' && n == 2) cells[y].assign(width, ' ');
                else if (text[end] == 'J' && !n) {
                    cells[y].replace(x, std::string::npos, width - x, ' ');
                    for (size_t k = y + 1; k < height; ++k) cells[k].assign(width, ' ');
                } else if (text[end] != 'm') strange = true;
                i = end;
            } else if (x == width) wide = true;
            else cells[y][x++] = text[i];
        }
    }
    std::string line(size_t at) const { return cells[at].substr(0, cells[at].find_last_not_of(' ') + 1); }
    std::string all() const {
        std::string text;
        for (size_t i = 0; i < height; ++i) text += line(i) + "\n";
        return text;
    }

  private:
    std::string rest;
};

// A line without its codes for color.
inline std::string plain(const std::string& line) {
    std::string out;
    for (size_t i = 0; i < line.size(); ++i)
        if (line[i] == '\x1b') i = line.find('m', i);
        else out += line[i];
    return out;
}

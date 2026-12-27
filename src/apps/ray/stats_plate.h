#pragma once
#include "picture_text.h"
#include "stats.h"

// The figures of --stats on a small plate for the corner of the picture. What
// it looks like is decided here, without Qt and Vulkan.
namespace stats {

struct Row {
    std::string label, value;
    bool warn = false;
    bool first = false; // of a group, with a gap above
};
// `passes` keeps the names seen so far. A pass that rests for a moment keeps
// its row, or everything below would jump.
std::vector<Row> rows(const Figures& f, std::vector<std::string>& passes);

struct Plate {
    enum Tone : uint8_t { Empty, Label, Value, Warning, Solid }; // of a pixel
    static constexpr int columns = 26, border = 5, gap = 5, margin = 12; // letters, then pixels at scale 1
    static constexpr int width = columns * picture_text::cellWidth - 1 + 2 * border, highest = 512;
    picture_text::Page page; // at scale 1, and empty where the window has no room
    int scale = 1;
};
// Labels to the left and values to the right, so that nothing moves when a
// number gets longer. In a low window the last groups go. `ratio` is that of
// the pixels of the window to those of the desktop.
Plate plate(std::vector<Row> rows, int windowWidth, int windowHeight, double ratio);
} // namespace stats

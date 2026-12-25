// The snow of a climate as a table of plain numbers, for whoever draws the ground.
// Ray reads it: docs/scene-format.md, "Snow on a planet".
#pragma once
#include "climate.h"
#include <cstdio>

namespace climate {
inline std::string snowTable(const Climate& c) {
    char number[32];
    std::string text = "# Share of the year under snow. A line for each latitude, evenly from the south pole to the north,\n# with a number for each height, from the sea up.\n";
    std::snprintf(number, sizeof number, "snow %d %d %g\n", Climate::places, Climate::heights, Climate::rise), text += number;
    for (const auto& row : c.snow)
        for (int h = 0; h < Climate::heights; ++h) std::snprintf(number, sizeof number, "%.3g%c", row[h], h + 1 < Climate::heights ? ' ' : '\n'), text += number;
    return text;
}
} // namespace climate

#pragma once
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace parametric {

// What a module of the generator shows about a place, as plain data. It knows
// nothing of windows. The editor draws any of them in the same way.
struct Panel {
    struct Row { std::string name, value, from; }; // and which code says so
    using Point = std::pair<double, double>;
    // Up is the logarithm to the base 10 of what `up` names.
    struct Chart {
        std::string across, up;
        Point low, high; // the corners of what is shown
        struct Area { std::string name; Point label; unsigned color; std::vector<Point> edge; }; // 0xRRGGBB
        struct Line { std::string name; unsigned color; std::vector<Point> points; bool arrow = false; };
        struct Mark { std::string name; Point at; unsigned color; };
        std::vector<Area> areas;
        std::vector<Line> lines;
        std::vector<Mark> marks;
    };
    std::string title, words; // the short name of what one sees, and a longer one
    std::vector<Row> rows;
    std::optional<Chart> chart;
    std::string note;
};

// Where to look: the name of the planet as in an address, degrees, and meters
// above the zero level.
struct PanelPlace { std::string body; double latitude = 0, longitude = 0, height = 0; };

// The panels that modules bring. `at` may take some milliseconds. It keeps
// nothing, so any thread may call it.
struct PanelSource {
    std::string id, name;
    std::function<Panel(const PanelPlace&)> at;
};
// All of them, the navigator first. The first call closes the list, since the
// windows keep references to what is in it.
const std::vector<PanelSource>& panels();
// Adds one from elsewhere, at the start of the program and from its main
// thread. Says why not if the id is taken or the list is closed, else nothing.
std::string addPanel(PanelSource source);
PanelSource navigatorPanel();

} // namespace parametric

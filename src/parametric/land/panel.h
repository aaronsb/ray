#pragma once
#include <atomic>
#include <functional>
#include <memory>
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

// What to show: the name of the planet as in an address, degrees, and meters
// above the zero level. `chosen` is the key of what one has picked on the page.
// Two things can stand at one place, so the place alone does not tell.
struct PanelPlace {
    std::string body;
    double latitude = 0, longitude = 0, height = 0;
    std::string chosen = {};
    std::shared_ptr<const std::atomic<bool>> dropped = {};
    // Whoever works for longer has to ask now and then whether anybody still
    // waits. Nobody can stop a thread from outside, so closing Ray waits for
    // one that does not ask, and two of them hold up all other panels.
    bool wanted() const { return !dropped || !*dropped; }
};

// The panels that modules bring. `at` is asked only while the camera is at a
// place, and may take some milliseconds. It keeps nothing, so any thread may
// call it.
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

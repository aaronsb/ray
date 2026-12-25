// The panel of the standpoint classification: what it says at the start of the
// planet and elsewhere, and that a panel is data without a window.
#include "land/climate.h"
#include "land/globe.h"
#include "land/panel.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

using namespace parametric;
static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) ++failures, printf("FAILED: %s\n", what);
}

int main() {
    const auto nothing = [](const PanelPlace&) { return Panel(); };
    check(addPanel({"elsewhere", "From elsewhere", nothing}).empty(), "a panel from elsewhere can be added");
    check(addPanel({"elsewhere", "Another", nothing}) == "There is a panel elsewhere already.", "but not two with one id");
    check(!addPanel({"navigator", "Another", nothing}).empty() && !addPanel({"", "Nameless", nothing}).empty() && !addPanel({"empty", "Empty", nullptr}).empty(), "nor the navigator again, one without an id or one that shows nothing");
    const auto find = [](const char* id) { return std::find_if(panels().begin(), panels().end(), [&](const auto& p) { return p.id == id; }); };
    check(panels().size() == 2 && find("elsewhere") != panels().end(), "both are in the list");
    const auto* before = panels().data();
    check(!addPanel({"late", "Late", nothing}).empty() && panels().size() == 2 && panels().data() == before, "which is closed once somebody has read it");
    if (find("navigator") == panels().end()) return printf("FAILED: there is no navigator\n"), 1;
    const auto& navigator = find("navigator")->at;
    const auto start = navigator({"1", 43.6907387, -10.0435876, 500});
    printf("%s, %s\n", start.title.c_str(), start.words.c_str());
    for (const auto& r : start.rows) printf("  %-32s %s (%s)\n", r.name.c_str(), r.value.c_str(), r.from.c_str());
    const auto valueOf = [](const Panel& p, const char* name) {
        for (const auto& r : p.rows)
            if (r.name == name) return r.value;
        return std::string();
    };
    check(start.title == "Short of rain, water freezes and melts by year", "the class of the start speaks of matter alone");
    check(valueOf(start, "Köppen") == "BSk, cold steppe", "and that of the plants, below it, is a cold steppe, since the planet has no sea");
    check(valueOf(start, "Lines it crosses") == "0 °C twice a year, by the means of the months", "it freezes in winter");
    check(valueOf(start, "What falls") == "151 mm of water a year. The light could lift about 830", "and gets less rain than the light could lift");
    check(navigator({"1", 3, 132, 900}).title == "Rain to spare, water never freezes", "in the wet tropics more falls than the light can lift");

    // The panel says what the climate says, and draws it.
    for (double lat = -88; lat <= 88; lat += 11) {
        const double lon = 7 * lat;
        const auto panel = navigator({"1", lat, lon, 0});
        const auto world = Climate::planet(1);
        const auto up = globe::direction(lat * M_PI / 180, lon * M_PI / 180);
        const auto here = Climate(world).at(up, world.height(up, 2));
        const auto year = here.year().warmth;
        const auto [cold, warm] = std::minmax_element(year.begin(), year.end());
        check(valueOf(panel, "Köppen").rfind(std::string(nameOf(here.kind())) + ", ", 0) == 0, "Köppen's class is that of the climate");
        check((panel.title.find("never melts") != std::string::npos) == (*warm < 0) && (panel.title.find("never freezes") != std::string::npos) == (*cold > 0), "the class names the lines that the months cross");
        if (!panel.chart) { check(false, "there is a chart"); continue; }
        const auto& c = *panel.chart;
        for (const auto& m : c.marks) check(std::isfinite(m.at.first + m.at.second) && m.at.first >= c.low.first && m.at.first <= c.high.first && m.at.second >= c.low.second && m.at.second <= c.high.second, "all marks lie on the chart");
        check(c.lines.back().arrow && c.lines.back().points[1].first < c.lines.back().points[0].first, "the air is full where it is colder");
    }

    check(navigator({"", 0, 0, 0}).rows.empty() && !navigator({"", 0, 0, 0}).note.empty(), "without a planet it says so");
    check(navigator({"1-plates-sea0.71", 0, 0, 0}).rows.empty(), "of a planet that it does not know it says nothing");

    const auto begun = std::chrono::steady_clock::now();
    for (int k = 0; k < 20; ++k) navigator({"1", 3. * k, 10. * k, 0});
    printf("%.1f ms for a place\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begun).count() / 20);

    for (const char* file : {"panel.h", "navigator.cpp"}) {
        std::ifstream in(std::string(RAY_LAND) + "/" + file);
        std::stringstream text;
        text << in.rdbuf();
        check(text.str().size() > 1000 && text.str().find("#include <Q") == std::string::npos && text.str().find("apps/ray") == std::string::npos, "a panel is made without Qt and without the program around it");
    }
    if (failures) return printf("%d failed\n", failures), 1;
    printf("navigator ok\n");
}

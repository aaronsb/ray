// The standpoint classification at a place, as a panel. It speaks of matter
// alone: what falls, which lines of its phases it crosses, and what holds the
// place at its warmth (ADR-024). Koeppen's classes divide it further where water
// falls and can be liquid. Warmth and rain come from climate.cpp, the balance,
// the air and the heat from standpoint.cpp.
#include "climate.h"
#include "globe.h"
#include "panel.h"
#include "standpoint.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>

namespace parametric {
namespace {

constexpr double kelvin = 273.15;
const Substance water{"water", 273.16, 611, 2.83e6, 2.5e6, .018};

std::string number(const char* form, double v) {
    char text[64];
    std::snprintf(text, sizeof text, form, v);
    return text;
}

std::string wordsOf(Koppen kind) {
    const std::string code = nameOf(kind);
    if (code[0] == 'A') return "tropical";
    if (code[0] == 'B') return std::string(code[2] == 'h' ? "hot " : "cold ") + (code[1] == 'W' ? "desert" : "steppe");
    if (code[0] == 'C' || code[0] == 'D') {
        const std::string season = code[1] == 's' ? ", dry summer" : code[1] == 'w' ? ", dry winter" : ", rain all year";
        return (code[0] == 'C' ? "temperate" : "cold winters") + season;
    }
    return code == "ET" ? "tundra" : code == "EF" ? "always below freezing" : "no class";
}

// Ice, liquid and vapor of water, over what goes on at the place: a puddle at
// the pressure of the air through the year, and the vapor in the air.
Panel::Chart phasesOf(const Year& year, double mean, double dew, double air) {
    using Point = Panel::Point;
    Panel::Chart out{"warmth, °C", "pressure, hPa", {-60, -1}, {60, 4.5}, {}, {}, {}};
    const auto full = [](double t) { return std::log10(water.saturated(t + kelvin) / 100); };
    std::vector<Point> ice, liquid;
    for (int t = -60; t <= 60; t += 2) (t <= 0 ? ice : liquid).push_back({t, full(t)});
    liquid.insert(liquid.begin(), ice.back());
    const auto closed = [](std::vector<Point> line, std::initializer_list<Point> rest) { return line.insert(line.end(), rest), line; };
    auto all = ice;
    all.insert(all.end(), liquid.begin() + 1, liquid.end());
    out.areas = {{"ice", {-40, 4.1}, 0xdfe9f3, closed(ice, {{0, 4.5}, {-60, 4.5}})}, {"liquid water", {35, 4.1}, 0xcfe3dc, closed(liquid, {{60, 4.5}, {0, 4.5}})},
                 {"vapor", {38, -.5}, 0xfbf4e6, closed(all, {{60, -1}, {-60, -1}})}};
    out.lines = {{"", 0x152e40, all}, {"", 0x152e40, {{0, full(0)}, {0, 4.5}}}};
    const auto [cold, warm] = std::minmax_element(year.warmth.begin(), year.warmth.end());
    const auto month = [&](auto at) { constexpr const char* names[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"}; return std::string(names[at - year.warmth.begin()]); };
    const double level = std::log10(air / 100), vapor = full(mean - dew);
    out.lines.push_back({"a puddle through the year", 0xb43d26, {{*cold, level}, {*warm, level}}});
    out.lines.push_back({"", 0x00706a, {{mean, vapor}, {mean - dew, vapor}}, true});
    out.marks = {{month(cold), {*cold, level}, 0xb43d26}, {month(warm), {*warm, level}, 0xb43d26}, {"vapor in the air", {mean, vapor}, 0x00706a}};
    return out;
}

Panel navigatorAt(const PanelPlace& place) {
    int64_t seed = 0;
    const char *first = place.body.data(), *last = first + place.body.size();
    if (const auto read = std::from_chars(first, last, seed); place.body.empty() || read.ec != std::errc() || read.ptr != last)
        return {"", "", {}, {}, place.body.empty() ? "This scene has no planet." : "Only planets that name nothing but a seed can be classified so far. This one is " + place.body + "."};
    constexpr double degree = M_PI / 180;
    const Climate::World world = Climate::planet(seed);
    const auto up = globe::direction(place.latitude * degree, place.longitude * degree);
    const double ground = world.height(up, 2);
    const auto here = Climate(world).at(up, ground);
    const Year year = here.year();
    const auto [cold, warm] = std::minmax_element(year.warmth.begin(), year.warmth.end());
    const double dew = here.spread(), air = 101325 * std::exp(-ground / 8000);

    // The Earth, whose size and air every planet of ours has.
    Body body;
    body.below = .087, body.tilt = 23.44, body.inertia = 0, body.air = 10300, body.pressure = air, body.heat = 1005;
    // 70 W/m2 are left over land to lift water, after what the ground radiates
    // away (Wild and others 2015), of the 236 that the Earth takes in. It is a
    // mean of all land: a wet forest gets more, and a bright desert less.
    body.reaches = .30;
    body.warmth = world.mean + kelvin, body.contrast = world.contrast;
    body.substances = {water};
    // The vapor is a mean of the whole body, that of the Earth, as in tests/standpoint.cpp. The rain is that of the place.
    body.substances[0].vapor = 1200, body.substances[0].falls = here.rain;
    const Standpoint stand = standAt(body, place.latitude);

    // The swing is that of climate.cpp, a fit to weather stations (Conrad 1946).
    // The balance in standpoint.cpp says 61 degrees at the start instead of 54,
    // since no heat goes into the ground there, and no wind carries any.
    const bool frozen = *warm < 0, crosses = *cold < 0 && *warm > 0;
    const bool wet = stand.falls == Standpoint::Falls::Wet;
    // Not "dry" and "wet": Koeppen and the UN draw their line for dry land much
    // lower, and by this balance nearly all of a planet without a sea is short.
    const std::string balance = frozen ? "Frost of water that never melts" : std::string(wet ? "Rain to spare" : "Short of rain") + (crosses ? ", water freezes and melts by year" : ", water never freezes");
    const char *climate = "climate.cpp", *standpoint = "standpoint.cpp";
    Panel out{balance, {}, {}, phasesOf(year, here.warmth, dew, air), {}};
    // The needs of plants are in these classes, so they stand below the class of the matter.
    if (const auto kind = here.kind(); kind != Koppen::None) out.rows.push_back({"Köppen", std::string(nameOf(kind)) + ", " + wordsOf(kind), climate});
    out.rows.insert(out.rows.end(), {
        {"What falls", number("%.0f mm of water a year. The light could lift ", here.rain) + number("about %.0f", std::round(body.reaches * stand.light * 8766 * 3600 / water.boils / 10) * 10), "climate.cpp, standpoint.cpp"},
        {"Lines it crosses", std::string(crosses ? "0 °C twice a year" : "none") + ", by the means of the months", climate},
        {"Swing", number("%.0f degrees, ", *warm - *cold) + number("%.0f to ", *cold) + number("%.0f °C", *warm), climate},
        {"Air", stand.keeps > 1 ? "evens out the day, since it keeps its warmth for " + number("%.0f days", stand.keeps) : "does not even out the day", standpoint},
        {"Heat", stand.heat == Standpoint::Heat::Star ? "from the star" : stand.heat == Standpoint::Heat::Below ? "from below" : "from the star and from below", standpoint},
        {"Dew point", number("%.0f degrees below the warmth. Rising air is full ", dew) + number("about %.0f m up", std::round(dew * 12.5) * 10), climate},
        {"Forest", "by height and slope, not by climate", "planet.cpp"},
        {"Ground", number("%.0f m above the zero level", ground), "planet.cpp"}});
    out.note = "For the ground below the camera.";
    return out;
}

} // namespace

const std::vector<PanelSource>& panels() {
    static const std::vector<PanelSource> all{{"navigator", "Navigator", navigatorAt}};
    return all;
}

} // namespace parametric

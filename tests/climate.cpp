// The climate of a place: the names of Koeppen and Geiger, and that water,
// wind and mountains act on warmth and rain as they should.
#include "land/globe.h"
#include "land/world_map.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <sys/resource.h>
#include <thread>
#include <unistd.h>

using parametric::Climate;
using parametric::Koppen;
using parametric::Planet;
using parametric::WorldMap;
using parametric::Year;
using Vec = Climate::Vec;
static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) ++failures, printf("FAILED: %s\n", what);
}
static void named(const Year& year, const std::string& want) {
    const std::string got = nameOf(classOf(year));
    if (got != want) ++failures, printf("FAILED: %s came out as %s\n", want.c_str(), got.c_str());
}
constexpr double degree = M_PI / 180;
// Longitude counts to the east, which is where the planet turns.
static Vec place(double lat, double lon) { return parametric::globe::direction(lat * degree, lon * degree); }
static double lonOf(const Vec& up) { return parametric::globe::longitude(up) / degree; }

// A year as a wave with its top in July, and rain set for each half.
static Year wave(double cold, double warm, double winter, double summer) {
    Year y;
    for (int m = 0; m < 12; ++m) {
        y.warmth[m] = (warm + cold) / 2 - (warm - cold) / 2 * std::cos(m * M_PI / 6);
        y.rain[m] = m >= 3 && m < 9 ? summer : winter;
    }
    return y;
}

static void names() {
    // Herberton in Australia, table 2 of Peel and others 2007. It has both a
    // dry summer and a dry winter by the rules, and they give it to the winter.
    named({{23.2, 22.8, 21.9, 20.0, 17.9, 16.0, 15.5, 16.5, 18.6, 21.0, 22.4, 23.3},
           {238.4, 229.7, 214.4, 86.0, 46.9, 33.3, 22.0, 18.2, 16.5, 25.3, 77.3, 137.9}}, "Cwa");
    // One for each kind, a little inside its limits.
    named(wave(24, 28, 200, 200), "Af");
    named(wave(24, 28, 50, 400), "Am");
    named(wave(24, 28, 10, 200), "Aw");
    named(wave(12, 30, 5, 5), "BWh");
    named(wave(-10, 25, 5, 5), "BWk");
    named(wave(12, 30, 35, 35), "BSh");
    named(wave(-10, 25, 15, 15), "BSk");
    named(wave(8, 24, 90, 20), "Csa");
    named(wave(8, 20, 90, 20), "Csb");
    named(wave(2, 11, 90, 20), "Csc");
    named(wave(8, 24, 10, 150), "Cwa");
    named(wave(8, 20, 10, 150), "Cwb");
    named(wave(2, 11, 10, 150), "Cwc");
    named(wave(8, 24, 80, 80), "Cfa");
    named(wave(8, 20, 80, 80), "Cfb");
    named(wave(2, 11, 80, 80), "Cfc");
    named(wave(-8, 24, 90, 20), "Dsa");
    named(wave(-8, 20, 90, 20), "Dsb");
    named(wave(-20, 12, 90, 20), "Dsc");
    named(wave(-42, 12, 90, 20), "Dsd");
    named(wave(-8, 24, 10, 150), "Dwa");
    named(wave(-8, 20, 10, 150), "Dwb");
    named(wave(-20, 12, 10, 150), "Dwc");
    named(wave(-42, 12, 10, 150), "Dwd");
    named(wave(-8, 24, 80, 80), "Dfa");
    named(wave(-8, 20, 80, 80), "Dfb");
    named(wave(-20, 12, 80, 80), "Dfc");
    named(wave(-42, 12, 80, 80), "Dfd");
    named(wave(-20, 8, 40, 40), "ET");
    named(wave(-50, -5, 20, 20), "EF");
    // The limits themselves: half of 560 mm for a desert, and 0 degrees.
    named(wave(12, 30, 22, 22), "BWh"), named(wave(12, 30, 25, 25), "BSh");
    named(wave(1, 20, 80, 80), "Cfb"), named(wave(-1, 20, 80, 80), "Dfb");
    // Rain in summer is worth less, since more of it goes up again: 498 mm are
    // a steppe, and in winter or all year they are not.
    named(wave(8, 24, 10, 73), "BSk"), named(wave(8, 24, 73, 10), "Csa"), named(wave(8, 24, 41.5, 41.5), "Cfa");
    // Half a year later, for the south, the names are the same.
    const Year north = wave(8, 24, 90, 20);
    Year south;
    for (int m = 0; m < 12; ++m) south.warmth[m] = north.warmth[(m + 6) % 12], south.rain[m] = north.rain[(m + 6) % 12];
    named(south, "Csa");
}

// Maps from a file, as another tool would write them.
static void files() {
    const std::string path = (std::filesystem::temp_directory_path() / ("ray-climate-" + std::to_string(getpid()) + ".map")).string();
    const auto save = [&](const std::string& head, const std::vector<float>& values) {
        std::ofstream out(path, std::ios::binary);
        out << head;
        out.write(reinterpret_cast<const char*>(values.data()), std::streamsize(values.size() * sizeof(float)));
    };
    const auto load = [&] { return std::make_shared<const WorldMap>(path); };
    const auto fails = [&](const std::string& head, size_t count, const char* what) {
        save(head, std::vector<float>(count));
        try { load(); } catch (const std::runtime_error&) { return; }
        ++failures, printf("FAILED: a map %s is read\n", what);
    };
    // Four cells around the ball and two up, south first.
    const std::string head = "ray-map 1\nsize 4 2\nfrom -180 -90\nstep 90\nunknown -1\nfields height class\ndata\n";
    save(head, {10, 20, 30, 40, 50, 60, 70, 80, 1, 2, 3, 4, 5, 6, -1, 8});
    const auto map = load();
    check(std::abs(map->read("height", place(-45, -135)) - 10) < 1e-9 && std::abs(map->read("height", place(45, 45)) - 70) < 1e-9, "the middle of a cell has its value, from the south-west on");
    check(std::abs(map->read("height", place(-45, 0)) - 25) < 1e-9 && std::abs(map->read("height", place(0, -45)) - 40) < 1e-9, "between cells lies the mean");
    check(std::abs(map->read("height", place(-45, 180)) - 25) < 1e-9, "the map closes at the back");
    check(std::abs(map->read("height", place(-45, -90), 2e7) - 35) < 1e-9, "a wide cell has the mean of many");
    check(map->nearest("class", place(80, -170)) == 5 && std::isnan(map->nearest("class", place(30, 10))), "classes are not mixed, and what is unknown stays so");
    check(std::isnan(map->read("rain", place(0, 0))) && !map->has("rain"), "a field that is not there is not known");
    // A part of the world.
    save("ray-map 1\nsize 2 2\nfrom 170 40\nstep 10\nfields height\ndata\n", {1, 2, 3, 4});
    check(std::abs(load()->read("height", place(45, 175)) - 1) < 1e-9 && std::abs(load()->read("height", place(55, -175)) - 4) < 1e-9, "a small map lies where it says, also across the back");
    check(std::abs(load()->read("height", place(45, 171)) - 1) < 1e-9, "and its two ends do not touch");
    check(std::isnan(load()->read("height", place(45, 165))) && std::isnan(load()->read("height", place(65, 175))), "and knows nothing beyond its edge");

    fails("ray-map 2\nsize 1 1\nfields a\ndata\n", 1, "of another version");
    fails("ray-map 1\nsize 1 2\nfields a\ndata\n", 1, "with too little data");
    fails("ray-map 1\nsize 1 1\nfields a\ndata\n", 2, "with too much data");
    fails("ray-map 1\nsize 1 1\ndata\n", 0, "without fields");
    fails("ray-map 1\nsize 5 1\nstep 90\nfields a\ndata\n", 5, "that goes around more than once");
    fails("ray-map 1\nsize 1 1\nfeilds a\ndata\n", 1, "with a word that is not known");

    // A header may ask for more than there is, and no memory is taken for that.
#ifndef __SANITIZE_ADDRESS__
    rlimit before{};
    getrlimit(RLIMIT_AS, &before);
    const rlimit few{std::min<rlim_t>(rlim_t(8) << 30, before.rlim_max), before.rlim_max};
    setrlimit(RLIMIT_AS, &few); // 8 GB, and the map would take 17
#endif
    try {
        save("ray-map 1\nsize 65536 65536\nfrom -65 -65\nstep 0.002\nfields height rain\ndata\n", {1, 2, 3}), load();
        check(false, "a map that is much too short is read");
    } catch (const std::exception& e) { check(std::string(e.what()).find("ends before the field \"height\"") != std::string::npos, "a short map tells which field is missing"); }
#ifndef __SANITIZE_ADDRESS__
    setrlimit(RLIMIT_AS, &before);
#endif
    // The step is often rounded, down or up, and the map still closes.
    for (const char* step : {"0.8333333", "0.8333334", "0.833"}) {
        std::vector<float> values(432 * 216);
        for (size_t k = 0; k < values.size(); ++k) values[k] = float(k % 432);
        save(std::string("ray-map 1\nsize 432 216\nfrom -180 -90\nstep ") + step + "\nfields height\ndata\n", values);
        const auto map = load();
        check(std::abs(map->nearest("height", place(0, 179.99999)) - 431) < 1e-9 && std::abs(map->nearest("height", place(0, -179.99999))) < 1e-9, "a map with a rounded step has all of its cells");
        check(!std::isnan(map->read("height", place(90, 0))) && !std::isnan(map->read("height", place(-90, 0))) && std::abs(map->read("height", place(0, 180)) - 215.5) < .01, "and reaches both poles and the back");
    }
    fails("ray-map 1\nsize 5 1\nfrom -180 0\nstep 80\nfields a\ndata\n", 5, "that goes around by half a cell too much");
    // Longitudes are those of the viewer, whose start is at 43.69 north and
    // 10.04 west on its planet 1, as docs/scene-controls.md says.
    {
        std::vector<float> values(360 * 180);
        for (size_t k = 0; k < values.size(); ++k) values[k] = float(double(k % 360) - 179.5);
        save("ray-map 1\nsize 360 180\nfrom -180 -90\nstep 1\nfields east\ndata\n", values);
        check(std::abs(load()->read("east", Planet::start) + 10.0435876) < 1e-3 && std::abs(lonOf(Planet::start) + 10.0435876) < 1e-6, "a map and an address mean the same longitude");
    }

    // Our own rule written to a file and read back gives the same climate.
    Climate::World w;
    w.height = [](const Vec& up, double) { return 1000 + 1000 * up[1]; };
    w.sea = [](const Vec& up, double) { return lonOf(up) > 0 ? 0. : 1.; };
    const Climate rule(w);
    std::array<std::vector<float>, 6> grid;
    for (int j = 0; j < 90; ++j)
        for (int i = 0; i < 180; ++i) {
            const auto up = place(-89 + 2 * j, -179 + 2 * i);
            const auto p = rule.at(up);
            int k = 0;
            for (const double v : {w.height(up, 0), w.sea(up, 0), p.warmth, p.swing, p.rain, p.summer}) grid[k++].push_back(float(v));
        }
    std::vector<float> values;
    for (const auto& g : grid) values.insert(values.end(), g.begin(), g.end());
    save("ray-map 1\nsize 180 90\nfrom -180 -90\nstep 2\nfields height sea warmth swing rain summer\ndata\n", values);
    const auto back = climateFrom(load());
    for (const double lat : {-61., -9., 25., 47., 71.}) {
        const auto up = place(lat, 61);
        const auto a = rule.at(up), b = back(up, w.height(up, 0)), high = back(up, w.height(up, 0) + 1000);
        check(a.kind() == b.kind() && std::abs(a.warmth - b.warmth) < 1e-4 && std::abs(a.rain - b.rain) < 1e-2, "a climate from a file is the one that was written");
        check(std::abs(b.warmth - high.warmth - 6.5) < 1e-6, "and gets colder above its own ground");
        check(b.north == a.north, "and knows its half of the ball");
    }
    const auto ground = worldFrom(load());
    check(std::abs(ground.height(place(31, 61), 0) - 1000 * (1 + std::sin(31 * degree))) < 1e-3 && ground.sea(place(31, -61), 0) == 1, "heights and sea come from it as well");
    save(head, std::vector<float>(16));
    try { climateFrom(load()), check(false, "a file without rain is no climate"); } catch (const std::runtime_error&) {}
    std::filesystem::remove(path);
}

int main() {
    names();
    files();

    // Land from 0 to 90 degrees east, sea around it, and a range of 2.5 km at
    // 20 degrees if asked for.
    const auto world = [](double range) {
        Climate::World w;
        w.height = [range](const Vec& up, double) { const double d = (lonOf(up) - 20) / 2; return range * std::exp(-d * d); };
        w.sea = [](const Vec& up, double) { const double lon = lonOf(up); return lon > 0 && lon < 90 ? 0. : 1.; };
        return w;
    };
    const Climate flat(world(0)), hills(world(2500));
    const auto coast = flat.at(place(48, 1)), inside = flat.at(place(48, 60)), ocean = flat.at(place(48, -40));
    check(coast.rain > 1.4 * inside.rain, "the inside of a continent is drier than its coast");
    check(coast.swing + 10 < inside.swing, "its winters are harder");
    check(ocean.rain > coast.rain && ocean.swing < coast.swing, "the sea is wetter and milder than its coast");
    // The dew point is close to the warmth at sea, and far below it in a desert.
    Climate::Place desert, forest;
    desert.warmth = 24, desert.rain = 60, forest.warmth = 12, forest.rain = 1100;
    check(std::abs(ocean.spread() - 4) < .01 && forest.spread() > 3 && forest.spread() < 8 && desert.spread() > 15 && desert.spread() < 25, "the dew point follows from rain and sea");
    check(coast.spread() < inside.spread(), "and lies lower inland");
    // Near the equator the Hadley cells bring vapor to all land, and in the belt
    // beside it they take it away. Outside of the tropics they do next to nothing.
    const auto kept = [&](double lat) { return flat.at(place(lat, 75)).rain / flat.at(place(lat, -100)).rain; };
    check(kept(0) > .95 && kept(-3) > .95, "land at the equator is as wet as the sea there");
    check(kept(18) < .1 && kept(-18) < .1, "at 18 degrees the inside of a continent is a desert");
    check(std::abs(kept(48) - .4) < .02, "and at 48 degrees it gets 40 % of the rain over the sea");
    // The west wind of the middle latitudes makes the west coast the mild one.
    check(coast.swing + 5 < flat.at(place(48, 89)).swing, "the wind brings the sea to the west coast");
    check(flat.at(place(8, 89)).rain > flat.at(place(8, 1)).rain, "the trade wind brings rain to the east coast");
    const auto near = hills.at(place(48, 18.5), 0), far = hills.at(place(48, 24), 0);
    check(near.rain > 1.5 * flat.at(place(48, 18.5)).rain, "the side of a range that faces the wind is wet");
    check(far.rain < .7 * flat.at(place(48, 24)).rain, "the side behind it is dry");
    check(hills.at(place(48, 26), 0).rain < .85 * flat.at(place(48, 26)).rain, "and it stays so for 400 km");

    const auto low = flat.at(place(48, 60), 0), high = flat.at(place(48, 60), 2000);
    check(std::abs(low.warmth - high.warmth - 13) < 1e-9, "2 km up it is 13 degrees colder");
    check(flat.at(place(0, 45)).warmth > low.warmth && low.warmth > flat.at(place(80, 45)).warmth, "it gets colder toward the pole");

    // North and south mirror each other, with the seasons turned around.
    const auto south = flat.at(place(-48, 60));
    check(std::abs(south.rain - inside.rain) < 1e-6 && std::abs(south.swing - inside.swing) < 1e-9, "south mirrors north");
    check(south.year().warmth[0] > south.year().warmth[6] && inside.year().warmth[0] < inside.year().warmth[6], "January is summer in the south");
    check(south.kind() == inside.kind(), "both have the same class");

    // The months add up to the numbers they were made from.
    for (const auto& p : {coast, inside, south, flat.at(place(20, 60))}) {
        const Year y = p.year();
        double mean = 0, all = 0, half = 0;
        for (int m = 0; m < 12; ++m) mean += y.warmth[m] / 12, all += y.rain[m], half += (m >= 3 && m < 9) == p.north ? y.rain[m] : 0;
        check(std::abs(mean - p.warmth) < 1e-9 && std::abs(all - p.rain) < 1e-6 && std::abs(half / all - p.summer) < .02, "months add up to the year");
    }

    // No step where the map of longitudes ends, nor at the poles.
    auto across = world(0);
    across.sea = [](const Vec& up, double) { return std::clamp((178 - std::abs(lonOf(up))) / 4, 0., 1.); };
    const Climate wide(across);
    check(std::abs(wide.at(place(40, 179.9999)).rain - wide.at(place(40, -179.9999)).rain) < .1, "no seam at 180 degrees");
    for (const double lat : {-90., 90.}) check(std::isfinite(flat.at(place(lat, 0)).rain + flat.at(place(lat, 0)).swing), "the poles have a climate");

    // On a ball that turns more slowly the dry belt lies further from the equator.
    const auto driest = [&](double day) {
        auto w = world(0);
        w.day = day;
        const Climate c(w);
        double best = 1e9, at = 0;
        for (double lat = 5; lat < 45; ++lat) if (const double rain = c.at(place(lat, -100)).rain; rain < best) best = rain, at = lat;
        return at;
    };
    check(driest(24) == 20 && driest(36) == 30, "a longer day moves the dry belt toward the pole");

    // Something else than water falls by its own numbers, and gets no class.
    auto strange = world(0);
    strange.falls = {"methane", 5.1e5};
    const auto other = Climate(strange).at(place(48, 1));
    check(other.rain > 4 * coast.rain && other.kind() == Koppen::None, "methane is lifted more easily, and has no class of Koeppen");

    // No sea is no sea: leaving it out and asking for none are the same.
    auto none = world(0), zero = world(0);
    none.sea = nullptr, zero.sea = [](const Vec&, double) { return 0.; };
    const auto a = Climate(none).at(place(8, 60)), b = Climate(zero).at(place(8, 60));
    check(a.rain == b.rain && a.swing == b.swing && a.rain < .5 * flat.at(place(8, -40)).rain, "a world without a sea is dry");

    // Ray's planet, from several threads at once.
    const Climate ours(Climate::planet(1));
    const auto start = [&] { const auto& s = Planet::start; const double r = std::hypot(s[0], s[1], s[2]); return Vec{s[0] / r, s[1] / r, s[2] / r}; }();
    const auto once = ours.at(start);
    std::array<Climate::Place, 6> all;
    std::vector<std::thread> pool;
    for (auto& p : all) pool.emplace_back([&] { p = ours.at(start); });
    for (auto& t : pool) t.join();
    for (const auto& p : all) check(p.rain == once.rain && p.warmth == once.warmth && p.swing == once.swing, "every thread gets the same");

    // What a call costs, beside a height.
    const Planet planet(1);
    const auto valley = ours.at(start, planet.height(start, 2));
    printf("start: %s, %.1f degrees, swing %.0f, %.0f mm\n", nameOf(valley.kind()), valley.warmth, valley.swing, valley.rain);
    constexpr int count = 400;
    double sum = 0;
    const auto time = [&](const auto& work) {
        const auto from = std::chrono::steady_clock::now();
        for (int k = 0; k < count; ++k) sum += work(place(89 * std::sin(k), 137.5 * k));
        return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - from).count() / count;
    };
    const double height = time([&](const Vec& up) { return planet.height(up, 2); }), coarse = time([&](const Vec& up) { return planet.height(up, 25000); });
    const double whole = time([&](const Vec& up) { return ours.at(up, 0).rain; });
    printf("height with cells of 2 m: %.1f us, of 25 km: %.1f us, climate: %.1f us (%g)\n", height, coarse, whole, sum > 0 ? 1. : 0.);
    if (failures) return printf("%d failed\n", failures), 1;
    printf("climate ok\n");
}

// Snow by latitude and height, from a table of plain numbers.
#include "land/globe.h"
#include "land/planet.h"
#include <cstdio>
#include <fstream>
#include <sstream>

using namespace parametric;
using Vec = Planet::Vec;
static int failures = 0;
static void check(bool ok, const std::string& what) {
    if (!ok && ++failures < 20) printf("FAILED: %s\n", what.c_str());
}
static std::shared_ptr<const Snow> table(const std::string& text) { std::istringstream in(text); return std::make_shared<const Snow>(in); }
static bool refused(const std::string& text) {
    try { table(text); } catch (const std::runtime_error&) { return true; }
    return false;
}
struct Share { double snow = 0, forest = 0, count = 0; };
// Over ground between two heights above the sea, along a circle of latitude
static Share along(const Planet& planet, double degrees, double low, double high, int level) {
    Share out;
    const double sea = planet.seaLevel() == Planet::none ? 0 : planet.seaLevel();
    for (int k = 0; k < 120; ++k) {
        const auto g = planet.ground(Planet::under(globe::direction(degrees * M_PI / 180, k * 3 * M_PI / 180), level));
        for (int j = 0; j < Planet::cells; ++j)
            for (int i = 0; i < Planet::cells; ++i) {
                const double y = g.height[size_t(j) * (Planet::cells + 1) + i] - sea;
                if (y < low || y > high) continue;
                const auto cover = g.cover[size_t(j) * Planet::cells + i];
                ++out.count, out.snow += cover == Land::Snow, out.forest += cover <= Land::Forest3;
            }
    }
    out.snow /= std::max(1., out.count), out.forest /= std::max(1., out.count);
    return out;
}

int main(int count, char** argument) {
    std::ifstream file(count > 1 ? argument[1] : "scenes/planet/earth.snow");
    check(bool(file), "the table of the Earth is there");
    if (!file) return 1;
    const auto earth = std::make_shared<const Snow>(file);
    const auto at = [&](double degrees) { return earth->at(degrees * M_PI / 180); };
    check(std::abs(at(43.7).open - 1950) < 250, "in the valley of the scenes snow lies from about the height that it always had there, not from " + std::to_string(at(43.7).open));
    check(at(0).open > 4500 && at(0).open < 5500, "at the equator only high mountains have snow");
    check(at(85).open < 0 && at(-85).forest < 0, "at the poles it lies down to the sea");
    check(at(60).forest > at(60).open, "a forest keeps its place where snow melts in summer");

    const Planet before(1), after = before.snowed(earth);
    const Vec start = Planet::start;
    for (int level : {0, 3, 6, 9}) {
        const auto tile = Planet::under(start, level);
        const auto a = before.ground(tile), b = after.ground(tile);
        check(a.height == b.height && a.point == b.point && a.normal == b.normal, "snow moves no ground");
        int other = 0;
        for (size_t k = 0; k < a.cover.size(); ++k) other += a.cover[k] != b.cover[k];
        check(other < .05 * double(a.cover.size()), "around the start nearly all stays as it was, at level " + std::to_string(level) + " but for " + std::to_string(other) + " cells of 4096");
    }
    const auto trees = Planet::under(start, 0);
    check(before.plants(before.ground(trees, true)).size() == after.plants(after.ground(trees, true)).size(), "the forest at the start is the same");

    // A tile is the same whichever way it was reached, and a coarse one has as
    // much snow as the four that take its place.
    double most = 0;
    int mixed = 0;
    for (int k = 0; k < 60; ++k) {
        const auto tile = Planet::under(globe::direction((k % 12 * 15 - 82) * M_PI / 180, k * 2.4), 6 + k % 4);
        const auto whole = after.ground(tile);
        check(whole.cover == after.surface(tile).cover, "a tile has the same cover, seen near or from above");
        double fine = 0, coarse = 0;
        for (const auto c : whole.cover) coarse += c == Land::Snow;
        for (int part = 0; part < 4; ++part)
            for (const auto c : after.ground(tile.child(part)).cover) fine += c == Land::Snow;
        coarse /= double(whole.cover.size()), fine /= 4 * double(whole.cover.size());
        mixed += coarse > .05 && coarse < .95, most = std::max(most, std::abs(fine - coarse));
    }
    printf("snow changes by at most %.1f %% of a tile when four finer ones take its place, %d of 60 tiles have an edge of snow\n", 100 * most, mixed);
    check(mixed > 5 && most < .08, "snow stays when a tile splits");

    const Share pole = along(after, 85, 0, 3000, 7), old = along(before, 85, 0, 1200, 7);
    printf("at 85 degrees %.0f %% snow and %.0f %% forest, before %.0f and %.0f\n", 100 * pole.snow, 100 * pole.forest, 100 * old.snow, 100 * old.forest);
    check(old.forest > .1, "without a table a forest grows at the pole, or this test sees nothing");
    check(pole.forest == 0 && pole.snow > .6, "with it nothing grows there, and all that is not steep is white");
    const Share high = along(after, 0, 2300, 4200, 7), was = along(before, 0, 2300, 4200, 7);
    printf("at the equator, from 2300 to 4200 m, %.0f %% snow, before %.0f. Seen: %.0f cells\n", 100 * high.snow, 100 * was.snow, high.count);
    check(high.count > 100 && was.snow > .3 && high.snow < .02, "mountains at the equator lose the snow that lay there");

    check(refused("") && refused("snow 2 2 100 0 0 0") && refused("snow 2 2 100 0 0 0 1.5") && refused("snow 2 2 100 0 0 0 0 0") && refused("snow 1 2 100 0 0") && refused("hail 2 2 100 0 0 0 0"), "a table with something wrong is refused");
    check(!refused("# a remark\nsnow 2 2 100 # and one more\n0 1\n0 1\n"), "remarks are left out");
    // Bare ground: the same heights, one rock, the snow of the table, and nothing that grows, at each level.
    const std::array<float, 3> gray{.12f, .11f, .10f};
    const Planet rock = after.bared(gray);
    double mean = 0, count_ = 0;
    int white = 0, plants = 0;
    for (int k = 0; k < 40; ++k) {
        const auto tile = Planet::under(globe::direction((k % 10 * 17 - 77) * M_PI / 180, k * 2.4), k % 10);
        const auto was = after.ground(tile), is = rock.ground(tile);
        check(was.height == is.height && was.point == is.point, "bare ground has the same heights");
        for (size_t c = 0; c < is.cover.size(); ++c) {
            check(is.cover[c] == Land::Rock0 || is.cover[c] == Land::Rock1 || is.cover[c] == Land::Snow, "bare ground is rock or snow");
            check((is.cover[c] == Land::Snow) == (was.cover[c] == Land::Snow), "snow lies where it lay");
            white += is.cover[c] == Land::Snow;
            if (tile.level < 3 && is.cover[c] != Land::Snow) mean += is.color[c][1], ++count_;
            if (tile.level < 3) check(is.cover[c] == Land::Snow || (is.color[c][0] / is.color[c][2] > 1.19f && is.color[c][0] / is.color[c][2] < 1.21f), "all of it has one hue");
        }
        plants += int(rock.forest(is).size()) + (tile.level < 3 ? int(rock.plants(rock.ground(tile, true)).size()) : 0);
    }
    check(!plants && white > 1000 && std::abs(mean / count_ - .11) < .012, "nothing grows, and its color is the one that it was given, not " + std::to_string(mean / count_));
    // A frozen sea has one color, and all else stays.
    PlanetSpec spec;
    spec.landforms = "plates", spec.sea = .71;
    const Planet open = planetOf(spec), shut = open.iced(std::array<float, 3>{.6f, .7f, .8f});
    int frozen = 0, dry = 0;
    for (int k = 0; k < 24; ++k) {
        const auto tile = Planet::under(globe::direction((k % 8 * 20 - 70) * M_PI / 180, k * 2.4), k % 9);
        const auto was = open.surface(tile), is = shut.surface(tile);
        check(was.height == is.height && was.cover == is.cover, "ice moves nothing");
        for (size_t c = 0; c < is.color.size(); ++c)
            if (is.color[c] == was.color[c]) ++dry;
            else ++frozen, check(is.color[c][1] == .7f, "the frozen sea has its color");
    }
    check(frozen > 10000 && dry > 1000, "there is ice, and there is land");
    if (failures) printf("%d failed\n", failures);
    return failures > 0;
}

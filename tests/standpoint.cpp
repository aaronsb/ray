// Thirteen bodies, sorted by their values alone: what falls there, how far and
// by which clock the warmth swings, and where the heat comes from.
// Light, day, year, tilt and air are mostly from NASA's planetary fact sheets
// (nssdc.gsfc.nasa.gov/planetary/factsheet). What a ground sends back and stores,
// and the vapors and heats of substances, are round numbers. The checks compare
// the result with what was measured.
#include "land/standpoint.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

using namespace parametric;
using Falls = Standpoint::Falls;
using Clock = Standpoint::Clock;
using Size = Standpoint::Size;
using Heat = Standpoint::Heat;
static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) ++failures, printf("FAILED: %s\n", what);
}

const Substance water{"water", 273.16, 611, 2.83e6, 2.5e6, .018}, dioxide{"carbon dioxide", 216.6, 518000, 5.9e5, 3.5e5, .044};
const Substance sulfur{"sulfur dioxide", 197.7, 1670, 5.86e5, 3.9e5, .064}, methane{"methane", 90.7, 11700, 6.0e5, 5.1e5, .016};
const Substance ammonia{"ammonia", 195.4, 6060, 1.83e6, 1.37e6, .017}, acid{"sulfuric acid", 283.5, .01, 8e5, 7e5, .098}, rock{"rock", 1850, 1900, 5.47e6, 5e6, .1};
static Substance with(Substance s, double vapor, double falls = 0) { return s.vapor = vapor, s.falls = falls, s; }
static Substance under(Substance s) { return s.ground = true, s; }

struct Named { const char* name; Body body; };
static Body make(double light, double reflects, double below, double day, double year, double tilt, double inertia, std::vector<Substance> substances = {}) {
    Body b;
    b.light = light, b.reflects = reflects, b.below = below, b.day = day, b.year = year, b.tilt = tilt, b.inertia = inertia, b.substances = std::move(substances);
    return b;
}
static Body airy(Body b, double air, double pressure, double heat, double warmth, double contrast = 0, double reaches = .5) {
    b.air = air, b.pressure = pressure, b.heat = heat, b.warmth = warmth, b.contrast = contrast, b.reaches = reaches;
    return b;
}

int main() {
    const Body themis = make(139, .03, 0, 8.37, 48500, 0, 20, {under(water)});
    const Body moon = make(1361, .11, .018, 709, 8766, 1.5, 55);
    const Body ganymede = make(50.26, .35, 0, 171.7, 103982, 3.1, 70, {under(water)});
    const Body io = airy(make(50.26, .6, 1.2, 42.5, 103982, 3.1, 70, {with(sulfur, 1e-3)}), 5.6e-4, 1e-3, 600, 0);
    const Body mars = airy(make(586.2, .25, 0, 24.66, 16487, 25.19, 250, {with(dioxide, 605), with(water, .1)}), 170, 636, 770, 214);
    const Body earth = airy(make(1361, .306, .087, 24, 8766, 23.44, 0, {with(water, 1200, 983)}), 10300, 101325, 1005, 288, 28, .45);
    const Body titan = airy(make(14.82, .265, 0, 383, 257700, 26.7, 0, {with(methane, 7300, 11.5)}), 108000, 146700, 1040, 92.9, 2, .18);
    const Body venus = airy(make(2601.3, .77, 0, 2802, 5393, 2.6, 0, {with(acid, 50)}), 1.04e6, 9.2e6, 1100, 737);
    const Body jupiter = airy(make(50.26, .503, 7.485, 9.93, 103982, 3.13, 0, {with(ammonia, 26)}), 4030, 1e5, 12400, 165);
    const Body saturn = airy(make(14.82, .41, 2.84, 10.66, 258140, 26.73, 0, {with(ammonia, 12.5)}), 9580, 1e5, 12400, 134);
    const Body uranus = airy(make(3.69, .3, .04, 17.24, 736450, 82.2, 0, {with(methane, 2300)}), 11300, 1e5, 12000, 76);
    const Body neptune = airy(make(1.508, .29, .43, 16.11, 1444500, 28.32, 0, {with(methane, 1500)}), 8970, 1e5, 12000, 72);
    Body hot = airy(make(9.75e5, 0, 0, 0, 19.5, 0, 0, {with(rock, 1.7)}), 530, 25000, 12400, 1440);
    hot.wind = 5000, hot.radius = 7.4e7;

    for (const auto& [name, body] : {Named{"24 Themis", themis}, {"Moon", moon}, {"Ganymede", ganymede}, {"Io", io}, {"Mars", mars}, {"Earth", earth}, {"Titan", titan},
                                     {"Venus", venus}, {"Jupiter", jupiter}, {"Saturn", saturn}, {"Uranus", uranus}, {"Neptune", neptune}, {"WASP-43 b", hot}}) {
        const auto s = standAt(body, 0);
        printf("%-10s %4.0f to %4.0f K at the equator, the air keeps %.3g\n", name, s.coldest, s.warmest, s.keeps);
        double sum = 0;
        for (const auto& [words, share] : classesOf(body)) printf("           %3.0f %% %s\n", 100 * share, words.c_str()), sum += share;
        check(std::abs(sum - 1) < 1e-9, "the shares of a body sum to 1");
    }
    const auto is = [](const Body& b, double lat, Falls falls, Size size, Clock clock, Heat heat, double noon = 0) {
        const auto s = standAt(b, lat, noon);
        return s.falls == falls && s.size == size && s.clock == clock && s.heat == heat;
    };
    const auto near = [](double a, double b, double by) { return std::abs(a - b) <= by; };

    // Against what was measured.
    const auto noon = standAt(moon, 0), hole = standAt(moon, 88, 0, true);
    check(near(noon.coldest, 95, 5) && near(noon.warmest, 390, 5), "the Moon goes from 95 to 390 K");
    check(near(hole.here, 25, 3) && hole.heat == Heat::Below && hole.falls == Falls::Bare, "holes at its poles have 25 K");
    check(near(standAt(ganymede, 0).warmest, 150, 5) && near(standAt(ganymede, 0).coldest, 90, 6), "Ganymede goes from 90 to 150 K");
    check(near(dioxide.pressure, 518000, 1) && near(with(dioxide, 605).settles(), 148, 2), "the air of Mars freezes at 148 K");
    const auto frosty = [&](double lat) { const auto w = standAt(mars, lat).what; return std::find(w.begin(), w.end(), "carbon dioxide") != w.end(); };
    check(!frosty(35) && frosty(55) && standAt(mars, 55).coldest > 146, "which it does beyond 50 degrees, give or take 15");

    // The classes of the record.
    check(is(moon, 0, Falls::Bare, Size::Strong, Clock::Day, Heat::Star), "the Moon is bare and strong by day");
    check(is(themis, 0, Falls::Bare, Size::Strong, Clock::Day, Heat::Star) && standAt(themis, 88).falls == Falls::Frost, "the asteroid is bare, with frost at the poles");
    check(is(ganymede, 0, Falls::Bare, Size::Strong, Clock::Day, Heat::Star) && standAt(ganymede, 80).falls == Falls::Frost, "Ganymede is bare, with frost toward the poles");
    check(is(io, 0, Falls::Frost, Size::Marked, Clock::Day, Heat::Star), "Io has frost, marked by day");
    Body vent = io;
    vent.below = 100;
    check(standAt(vent, 0).heat == Heat::Below && standAt(vent, 0).falls == Falls::Bare, "and none beside a volcano, which warms it from below");
    check(is(mars, 0, Falls::Frost, Size::Strong, Clock::Day, Heat::Star), "Mars has frost, strong by day");
    check(standAt(earth, 0).falls == Falls::Dry || standAt(earth, 0).falls == Falls::Wet, "water rains on the Earth");
    check(standAt(earth, 0).keeps > 1 && standAt(earth, 50).clock == Clock::Year, "whose air evens out the day, and leaves the year");
    check(is(titan, 0, Falls::Dry, Size::Even, Clock::Year, Heat::Star) && standAt(titan, 0).what == std::vector<std::string>{"methane"}, "Titan is dry at the equator, and methane rains there");
    check(is(venus, 0, Falls::Bare, Size::Even, Clock::Day, Heat::Star) && classesOf(venus)[0].second > .9, "Venus is one class, bare and even");
    check(is(jupiter, 0, Falls::Bare, Size::Even, Clock::Year, Heat::Both), "Jupiter at 1 bar is bare, even, warmed from both");
    check(is(saturn, 0, Falls::Frost, Size::Even, Clock::Year, Heat::Both), "Saturn is the same with ammonia");
    check(is(uranus, 0, Falls::Frost, Size::Even, Clock::Year, Heat::Star), "Uranus has methane and is warmed by the star");
    check(is(neptune, 0, Falls::Frost, Size::Even, Clock::Year, Heat::Both), "Neptune is warmed from both");
    const auto lit = standAt(hot, 0), dark = standAt(hot, 0, 180);
    check(lit.falls == Falls::Bare && dark.falls == Falls::Frost && lit.clock == Clock::Place && lit.size == Size::Strong && lit.keeps < 1, "the hot giant is bare on its lit side, with rock on the dark one");
    check(near(dark.here, 870, 90), "which has about 870 K");
    Body lost = make(0, 0, .087, 24, 8766, 0, 100);
    check(near(standAt(lost, 0).here, 35, 2) && standAt(lost, 0).heat == Heat::Below, "without a star it is 35 K, warmed from below");

    // A pole gets sin(tilt) / pi of the light over the year, here 127 W/m2.
    check(standAt(make(1000, 0, 40, 24, 8766, 23.44, 100), 90).heat == Heat::Star && standAt(make(1000, 0, 45, 24, 8766, 23.44, 100), 90).heat == Heat::Both, "poles get the light that they should");

    // Rain that is more than the light can lift stays.
    Body swamp = titan;
    swamp.substances[0].falls = 400;
    check(standAt(swamp, 80).falls == Falls::Wet, "enough rain makes it wet");

    // The code knows bodies by their values alone.
    for (const char* file : {"standpoint.cpp", "standpoint.h"}) {
        std::ifstream in(std::string(RAY_LAND) + "/" + file);
        std::stringstream text;
        text << in.rdbuf();
        check(text.str().size() > 1000, "the source can be read");
        for (const char* name : {"Themis", "Moon", "Ganymede", "Mars", "Titan", "Venus", "Jupiter", "Saturn", "Uranus", "Neptune", "WASP", "methane", "ammonia"})
            check(text.str().find(name) == std::string::npos, "the code names no body and no substance but water in a comment");
    }
    if (failures) return printf("%d failed\n", failures), 1;
    printf("standpoint ok\n");
}

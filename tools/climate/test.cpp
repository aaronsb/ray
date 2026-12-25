// The limits that were set before the first run, and what has to hold for any body.
#include "climate.h"
#include <chrono>
#include <cstdio>
using namespace climate;

static int failed = 0;
static void line(const char* what, double v, double lo, double hi) {
    const bool good = v >= lo && v <= hi; failed += !good;
    std::printf("  %-52s %8.2f   %g to %g   %s\n", what, v, lo, hi, good ? "yes" : "NO");
}
static double least(const std::vector<double>& v) { return *std::min_element(v.begin(), v.end()); }
static double most(const std::vector<double>& v) { return *std::max_element(v.begin(), v.end()); }

// Share of sea for each 10 degrees from the south pole, rounded. Together .71 of the ball, as measured
static Causes earth() { Causes c; c.seas = {0, .24, .90, .99, .97, .89, .77, .78, .76, .77, .74, .62, .57, .48, .43, .29, .71, .90}; return c; }
static Causes mars() {
    Causes c; c.light = 589, c.round = .0934, c.nearest = 251, c.tilt = 25.19, c.day = 24.62, c.year = 687, c.gravity = 3.71;
    c.pressure = 610, c.molar = .0434, c.heat = 770, c.carbon = 580, c.sea = 0; return c;
}

int main() {
    const Model model(earth()); Model world = model; const Result r = world.run(); const int n = int(r.bands.size());
    const auto at = [&](double lat) -> const Band& { return r.bands[std::clamp(int((lat + 90) / 180 * n), 0, n - 1)]; };
    const auto snow = [&](double lat) { return (world.snowLine(at(lat)) + world.snowLine(at(-lat))) / 2000; };
    std::printf("The Earth. The constants were tuned to it, so this shows only that they still fit\n");
    line("settles within the years, 1 is yes", r.settled, 1, 1), line("mean at sea level, C", r.mean - 273.15, 13, 17), line("light sent back", r.albedo, .27, .33);
    line("ice on the sea at 88 north in summer, share", least(at(88).floe), .1, 1), line("snow at 88 south that stays, 1 is yes", least(at(-88).snow) > 0, 1, 1);
    line("snow stays above, at the equator, km", snow(1), 4.5, 5.5), line("at 45 degrees, km", snow(45), 2.3, 3.3), line("at 80 degrees, km", snow(80), 0, .5);

    const Result q = Model(mars()).run(); double south = 90, north = 90, left = 0;
    for (const Band& b : q.bands) {
        const double lat = std::abs(b.lat) * 360 / tau, edge = lat - 90. / q.bands.size();
        if (most(b.frost) > 1) (b.lat < 0 ? south : north) = std::min(b.lat < 0 ? south : north, edge);
        if (lat > 45 && lat < 60) left = std::max(left, least(b.frost));
    }
    std::printf("Mars. Nothing was tuned to it\n");
    line("mean, K", q.mean, 205, 215), line("frost of carbon dioxide reaches, south, degrees", south, 45, 55), line("and north", north, 45, 55), line("left of it there in summer, kg/m2", left, 0, 0);

    std::printf("Less light, and more again. The tuning asked for one thing here: not white at .97\n");
    double down = 0, back = 0;
    for (double s = 1; s > .5 && !down; s -= .01) { Causes c = earth(); c.light *= s; if (Model(c).run().white > .8) down = s; }
    for (double s = .9; s < 2 && !back; s += .01) { Causes c = earth(); c.light *= s, c.start = 210; if (Model(c).run().white < .5) back = s; }
    line("the Earth turns white at this share of its light", down, .5, .99), line("and thaws only at", back, down + .01, 2);

    std::printf("Any body\n");
    Body a, b; a.tilt = 23.44, a.sea = .7, b.tilt = 60, b.sea = .3, b.pressure = .5; const double first = climateOf(a).warmth, second = climateOf(b).warmth;
    line("the same in another order, K apart", std::abs(climateOf(b).warmth - second) + std::abs(climateOf(a).warmth - first), 0, 0);
    Body level = a, steep = a; level.tilt = 0, steep.tilt = 60; const Climate l = climateOf(level), s = climateOf(steep);
    line("poles against the equator with no tilt, K", l.poles - l.equator, -100, -20), line("with 60 degrees", s.poles - s.equator, -10, 60);
    Body fast = a, slow = a; fast.day = 12, slow.day = 100; const Climate f = climateOf(fast), w = climateOf(slow);
    line("a slow planet is more even than a fast one, K", (f.equator - f.poles) - (w.equator - w.poles), 5, 200);
    int loose = 0, broken = 0, beyond = 0; // a grid over what a generator may ask for
    for (double light : {.01, .2, .8, 1., 1.5, 6.}) for (double pressure : {0., .001, .1, 1., 10., 100.}) for (double tilt : {0., 30., 90.}) for (double sea : {0., .5, 1.}) for (double day : {5., 24., 2000.}) {
        Body x; x.light = light, x.pressure = pressure, x.tilt = tilt, x.sea = sea, x.day = day, x.eccentricity = .1; const Climate c = climateOf(x);
        if (!c.outside.empty()) { ++beyond, broken += !std::isnan(c.warmth); continue; }
        loose += !c.settled, broken += !(c.warmth > 10 && c.warmth < 2000 && c.white >= 0 && c.white <= 1 && c.albedo >= 0 && c.albedo <= 1 && c.snow[9][24] >= 0);
    }
    line("972 bodies: with a number that cannot be", broken, 0, 0), line("not settled after 400 years, and all say so", loose, 0, 48);
    std::printf("  %d of them are outside of the range and have no numbers\n", beyond);

    std::printf("Carbon dioxide that follows the warmth. Nothing was tuned to it\n");
    Body e; e.eccentricity = .0167, e.tilt = 23.44, e.sea = .71; Body v = e; v.volcanoes = 1; const Climate given = climateOf(e), follows = climateOf(v);
    line("the Earth keeps its warmth, K apart", std::abs(follows.warmth - given.warmth), 0, .5);
    const auto far = [&](double distance, double volcanoes, bool warm) { Body x = e; x.light = 1 / (distance * distance), x.volcanoes = volcanoes, x.warm = warm; return climateOf(x); };
    line("at 1.15 of the distance, white as given, share", far(1.15, 0, true).white, .8, 1), line("and where it follows", far(1.15, 1, true).white, 0, .5);
    line("a white start is forgotten there, K apart", std::abs(far(1.15, 1, false).warmth - far(1.15, 1, true).warmth), 0, .1);
    line("nearer there is less of it, bar", far(.9, 1, true).carbonDioxide, 0, follows.carbonDioxide / 2);
    line("without volcanoes to fill it up, a tenth: colder, K", follows.warmth - far(1, .1, true).warmth, 1, 40);

    // A planet on its side with little air of its own. Its hot dry summers once used up all carbon dioxide,
    // and it lost 95 K while its star got twice as bright.
    Body side; side.eccentricity = 0.00315975, side.tilt = 102.319, side.day = 12.2819, side.period = 260.367, side.gravity = 8.83266, side.pressure = 0.0193066, side.nitrogen = 0.997058, side.carbonDioxide = 0.00293812, side.methane = 3.56434e-06, side.airWeight = 28.057, side.sea = 0.967128, side.volcanoes = 0.623625;
    double before = 0, falls = 0;
    for (double light : {.25, .32, .39, .52, .68, .88}) { side.light = light; const double now = climateOf(side).warmth; falls = std::max(falls, before - now), before = now; }
    line("more light makes a planet on its side no colder, K", falls, 0, 3);

    std::printf("The year at one latitude\n");
    line("land at 60 degrees north: coldest month, K", given.coldestMonth[15], 240, 270), line("and warmest", given.warmestMonth[15], 280, 300);
    line("the equator between its months, K", given.warmestMonth[9] - given.coldestMonth[9], 0, 5);
    line("rain and snow at the equator, kg/m2", given.falls[9], 1200, 3500), line("and at the south pole", given.falls[0], 5, 400);
    line("ice on the sea at the north pole, share", given.seaIce[18], .5, 1), line("and at the equator", given.seaIce[9], 0, 0);
    std::printf("Outside of the range\n");
    Body triton; triton.light = .0011, triton.day = 141, triton.period = 60190, triton.gravity = .78, triton.pressure = 2.6e-6, triton.nitrogen = .99, triton.carbonDioxide = 0, triton.airWeight = 28;
    line("air of nitrogen that freezes gives no number, 1 is yes", std::isnan(climateOf(triton).warmth), 1, 1);
    Body venus; venus.light = 1.911, venus.pressure = 92, venus.nitrogen = .035, venus.carbonDioxide = .965, venus.airWeight = 43.45; Body titan; titan.light = .0109, titan.pressure = 1.467, titan.nitrogen = .95, titan.methane = .05, titan.carbonDioxide = 0, titan.sea = .02, titan.falls = "methane";
    line("Venus and Titan give no number, 1 is yes", std::isnan(climateOf(venus).warmth) && std::isnan(climateOf(titan).warmth), 1, 1);
    double ms = 1e9; for (int i = 0; i < 5; ++i) { const auto from = std::chrono::steady_clock::now(); Model p(earth()); const Result y = p.run(); double sum = 0; for (const Band& x : y.bands) sum += p.heights(x, 200, 50)[20].covered; if (sum >= 0) ms = std::min(ms, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count()); }
    std::printf("The Earth with its table of 45 latitudes and 50 heights: %.1f ms on one thread. The aim is under 20\n%s\n", ms, failed ? "FAILED" : "all limits hold");
    return failed != 0;
}

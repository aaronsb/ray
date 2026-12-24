// Planets of some seeds against numbers that were written down once, so that a
// change to code they share cannot move all of them unnoticed. The numbers of
// the planets that name no landforms come from main at 9b10e23, before there
// were other landforms.
//
// Heights may differ by a millimeter, since the last bit of a sine depends on the
// system. `reference_test --write` prints the table of the present code. Replace the
// table with that only if a planet is meant to look different.
#include "land/weather.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using parametric::Land;
using parametric::Planet;
using parametric::Weather;
using Vec = Planet::Vec;

static Vec spread(int k, int count) {
    const double y = 1 - (2 * k + 1.) / count, r = std::sqrt(1 - y * y), a = k * M_PI * (3 - std::sqrt(5.));
    return {r * std::cos(a), y, r * std::sin(a)};
}

struct World { std::string name; Planet planet; Weather weather; Vec start; };
static std::vector<World> worlds() {
    std::vector<World> out;
    for (const int seed : {1, 7}) out.push_back({"seed-" + std::to_string(seed), Planet(seed), Weather(seed), Planet::start});
#if __has_include("land/landforms.h")
    parametric::PlanetSpec spec;
    spec.landforms = "plates", spec.sea = .71;
    const Planet plates = planetOf(spec);
    const Vec home = plates.home();
    out.push_back({"plates", plates, Weather(1, plates, home), home});
#endif
    return out;
}

// What one line of the table holds: numbers that a change anywhere in the land,
// its plants or its clouds would move.
struct Line { std::string key; std::vector<double> values; };
static std::vector<Line> measure() {
    std::vector<Line> out;
    for (const auto& w : worlds()) {
        // Heights in meters: at the start, at places all over the ball, and at
        // the lowest of many, where hollows of today's land end.
        for (const double cell : {2., 64., 4096.}) {
            Line line{w.name + "-heights-" + std::to_string(int(cell)), {w.planet.height(w.start, cell)}};
            for (int k = 0; k < 8; ++k) line.values.push_back(w.planet.height(spread(k, 8), cell));
            out.push_back(line);
        }
        std::array<std::pair<double, int>, 5> low;
        low.fill({1e9, 0});
        for (int k = 0; k < 1500; ++k) {
            const std::pair<double, int> here{w.planet.height(spread(k, 1500), 512), k};
            if (here < low.back()) low.back() = here, std::sort(low.begin(), low.end());
        }
        Line lowest{w.name + "-lowest", {}};
        for (const auto& [y, k] : low) lowest.values.push_back(y);
        out.push_back(lowest);
        // Tiles: how many cells have each cover, the mean color, and what grows.
        for (const int level : {0, 1, 4, 9, 13}) {
            const auto g = w.planet.ground(Planet::under(w.start, level));
            Line covers{w.name + "-covers-" + std::to_string(level), std::vector<double>(Land::coverColors.size())};
            for (const auto c : g.cover) ++covers.values[c];
            out.push_back(covers);
            Line colors{w.name + "-colors-" + std::to_string(level), {0, 0, 0}};
            for (const auto& c : g.color) for (int i = 0; i < 3; ++i) colors.values[i] += c[i] / double(g.color.size());
            out.push_back(colors);
            if (level > 9) continue;
            Line grown{w.name + "-grown-" + std::to_string(level), {0, 0, 0, 0}};
            for (const auto& p : w.planet.plants(g)) ++grown.values[0], grown.values[1] += p.scale;
            for (const auto& p : w.planet.forest(g)) ++grown.values[2], grown.values[3] += p.area;
            out.push_back(grown);
        }
        Line sky{w.name + "-clouds", {}};
        for (const int k : {3, 11, 20}) {
            double count = 0, size = 0, high = 0, thick = 0;
            const auto tile = Planet::under(spread(k, 24), 6);
            const Vec from = tile.origin();
            for (const auto& c : w.weather.clouds(tile)) ++count, size += c.scale, high += std::hypot(from[0] + c.at[0], from[1] + c.at[1], from[2] + c.at[2]) - Planet::radius;
            for (const auto& p : w.weather.deck(Planet::under(spread(k, 24), 9))) thick += p.area / 1e6;
            for (const double v : {count, size, high, thick}) sky.values.push_back(v);
        }
        out.push_back(sky);
    }
    return out;
}

static const std::vector<Line> reference{
    {"seed-1-heights-2", {167.569608, 110.300852, 681.43116, 669.466232, 380.79698, 356.209034, 373.30123, 146.72171, 617.357844}},
    {"seed-1-heights-64", {161.311137, 109.980368, 680.782165, 668.640355, 383.629508, 358.204132, 375.055506, 149.059812, 619.250798}},
    {"seed-1-heights-4096", {637.06667, 185.418583, 558.266263, 675.417892, 306.044017, 38.0200648, 315.012928, 172.027842, 572.441576}},
    {"seed-1-lowest", {6.12772168, 6.14445404, 6.14971793, 6.16571483, 6.27131766}},
    {"seed-1-covers-0", {0, 996, 0, 3100, 0, 0, 0, 0, 0, 0, 0}},
    {"seed-1-colors-0", {0.0354589856, 0.062917967, 0.0324863297}},
    {"seed-1-grown-0", {1541, 1597.74631, 1044, 41428.6824}},
    {"seed-1-covers-1", {0, 961, 27, 3108, 0, 0, 0, 0, 0, 0, 0}},
    {"seed-1-colors-1", {0.0355131848, 0.0629604475, 0.032495607}},
    {"seed-1-grown-1", {1553, 1553.40271, 4578, 406380.973}},
    {"seed-1-covers-4", {0, 1616, 323, 1399, 138, 265, 65, 231, 21, 38, 0}},
    {"seed-1-colors-4", {0.0810311295, 0.0971603985, 0.0465007028}},
    {"seed-1-grown-4", {0, 0, 3476, 23964853}},
    {"seed-1-covers-9", {0, 754, 671, 243, 84, 38, 561, 137, 473, 618, 517}},
    {"seed-1-colors-9", {0.220777895, 0.230592831, 0.193006987}},
    {"seed-1-grown-9", {0, 0, 1752, 9.80882001e+09}},
    {"seed-1-covers-13", {0, 1310, 508, 890, 130, 284, 378, 538, 17, 17, 24}},
    {"seed-1-colors-13", {0.122762515, 0.129532041, 0.0616985478}},
    {"seed-1-clouds", {48, 50.2824765, 96786.4651, 18127.8654, 48, 55.4420725, 82754.3151, 15527.5989, 48, 47.1864914, 97550.9737, 2781.24944}},
    {"seed-7-heights-2", {451.548403, 166.830579, 808.410672, 608.604202, 46.295574, 333.028283, 345.359681, 871.713144, 263.241268}},
    {"seed-7-heights-64", {454.049508, 160.815275, 805.120318, 610.949463, 44.6829529, 329.234024, 346.836088, 879.588018, 260.887011}},
    {"seed-7-heights-4096", {432.887611, 193.483377, 577.037678, 623.430216, 36.2614181, 259.027098, 348.055756, 730.745681, 347.846147}},
    {"seed-7-lowest", {6.14618848, 6.19367595, 6.25875654, 6.27642693, 6.39361464}},
    {"seed-7-covers-0", {0, 0, 1, 0, 8, 0, 0, 4087, 0, 0, 0}},
    {"seed-7-colors-0", {0.359514174, 0.289617179, 0.129791499}},
    {"seed-7-grown-0", {1179, 1233.56617, 0, 0}},
    {"seed-7-covers-1", {0, 0, 0, 0, 0, 37, 0, 4059, 0, 0, 0}},
    {"seed-7-colors-1", {0.359187026, 0.289458, 0.129728999}},
    {"seed-7-grown-1", {0, 0, 0, 0}},
    {"seed-7-covers-4", {0, 0, 0, 0, 0, 456, 1209, 2431, 0, 0, 0}},
    {"seed-7-colors-4", {0.305705574, 0.259707025, 0.114853514}},
    {"seed-7-grown-4", {0, 0, 0, 0}},
    {"seed-7-covers-9", {0, 219, 71, 204, 13, 594, 1147, 1848, 0, 0, 0}},
    {"seed-7-colors-9", {0.263304999, 0.230215265, 0.101887939}},
    {"seed-7-grown-9", {0, 0, 507, 3.68232053e+09}},
    {"seed-7-covers-13", {0, 1252, 579, 788, 127, 237, 484, 596, 15, 12, 6}},
    {"seed-7-colors-13", {0.128720645, 0.133646665, 0.0615332034}},
    {"seed-7-clouds", {48, 46.7077301, 80907.8781, 8524.14567, 48, 55.8313685, 89937.9186, 22278.9148, 48, 48.9328249, 102085.39, 9952.55015}},
    {"plates-heights-2", {435.141122, -4265.35803, -3883.26478, 1608.88605, -5553.29094, 352.573916, 351.79231, 1324.37033, -3229.62704}},
    {"plates-heights-64", {436.280688, -4266.29094, -3883.66117, 1609.614, -5552.00961, 354.469106, 353.095485, 1338.71465, -3228.44841}},
    {"plates-heights-4096", {486.802181, -4230.83178, -3890.68871, 1552.20428, -5566.25767, 308.842895, 341.598627, 1046.96281, -3253.39585}},
    {"plates-lowest", {-8614.00177, -8497.01416, -8394.98236, -7783.31965, -7466.19365}},
    {"plates-covers-0", {0, 2714, 1378, 0, 4, 0, 0, 0, 0, 0, 0}},
    {"plates-colors-0", {0.0434716794, 0.0754111315, 0.0346738288}},
    {"plates-grown-0", {1990, 2051.43272, 1917, 159517.299}},
    {"plates-covers-1", {0, 2578, 956, 14, 548, 0, 0, 0, 0, 0, 0}},
    {"plates-colors-1", {0.0570302739, 0.080714842, 0.0345937508}},
    {"plates-grown-1", {2249, 2252.78972, 6606, 547949.473}},
    {"plates-covers-4", {0, 1639, 358, 1661, 438, 0, 0, 0, 0, 0, 0}},
    {"plates-colors-4", {0.0502036144, 0.0731406231, 0.0334707044}},
    {"plates-grown-4", {0, 0, 4096, 30182305.6}},
    {"plates-covers-9", {0, 1712, 625, 1242, 134, 4, 375, 3, 0, 0, 1}},
    {"plates-colors-9", {0.0595099487, 0.0844690532, 0.0390662853}},
    {"plates-grown-9", {0, 0, 3713, 2.27349783e+10}},
    {"plates-covers-13", {0, 1171, 565, 804, 74, 328, 543, 609, 2, 0, 0}},
    {"plates-colors-13", {0.131753787, 0.136035092, 0.0613157049}},
    {"plates-clouds", {48, 49.0480029, 96786.4651, 17045.9359, 48, 55.314289, 82754.3151, 15211.3581, 48, 47.187887, 97550.9737, 2781.49549}},
};

int main(int argc, char** argv) {
    const auto lines = measure();
    if (argc > 1 && !std::strcmp(argv[1], "--write")) {
        for (const auto& l : lines) {
            printf("    {\"%s\", {", l.key.c_str());
            for (size_t k = 0; k < l.values.size(); ++k) printf("%s%.9g", k ? ", " : "", l.values[k]);
            printf("}},\n");
        }
        return 0;
    }
    int failures = 0;
    if (lines.size() != reference.size()) ++failures, printf("FAILED: %zu lines and not %zu\n", lines.size(), reference.size());
    for (size_t i = 0; i < std::min(lines.size(), reference.size()); ++i) {
        const auto &is = lines[i], &was = reference[i];
#ifdef __clang__
        // The weather draws several random numbers within one call, and Clang
        // does that in another order than GCC.
        if (is.key.find("-clouds") != is.key.npos) continue;
#endif
        bool good = is.key == was.key && is.values.size() == was.values.size();
        for (size_t k = 0; good && k < is.values.size(); ++k) good = std::abs(is.values[k] - was.values[k]) <= 1e-3 + 1e-6 * std::abs(was.values[k]);
        if (good) continue;
        ++failures;
        printf("FAILED: %s was", was.key.c_str());
        for (const double v : was.values) printf(" %.4f", v);
        printf(" and is");
        for (const double v : is.values) printf(" %.4f", v);
        printf("\n");
    }
    if (failures) return printf("%d of %zu lines differ\n", failures, reference.size()), 1;
    printf("%zu lines are as they were\n", reference.size());
}

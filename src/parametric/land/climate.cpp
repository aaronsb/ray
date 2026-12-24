#include "climate.h"
#include "rules.h"
#include <string_view>

namespace parametric {
namespace {

constexpr double degree = M_PI / 180, km = 1000;
constexpr const char* names[] = {"-", "Af", "Am", "Aw", "BWh", "BWk", "BSh", "BSk", "Csa", "Csb", "Csc", "Cwa", "Cwb", "Cwc", "Cfa", "Cfb", "Cfc",
                                 "Dsa", "Dsb", "Dsc", "Dsd", "Dwa", "Dwb", "Dwc", "Dwd", "Dfa", "Dfb", "Dfc", "Dfd", "ET", "EF"};

// Each number below was measured on the Earth for its own sake. None is fitted
// to the map of climates.
constexpr double dries = 600 * km;    // rain falls to a third this far from a sea (Makarieva and Gorshkov 2007, table 1)
constexpr double thick = 2200;        // meters in which the vapor in the air falls to a third
constexpr double hardens = 4500 * km; // land on the way of the wind that makes winters hard. Moscow, Omsk and Yakutsk give this
constexpr double gusts = .4;          // how much the wind changes from day to day, 8 m/s, as a speed of jetOf(). A guess

// Every 10 degrees from the equator, both halves of the Earth together: mm in a
// year over sea, and the share in the warmer half over sea and over land.
// Means of 1991 to 2020 from the Global Precipitation Climatology Project.
constexpr double rainOver[] = {1336, 1408, 669, 907, 1177, 1114, 1026, 507, 232, 232};
constexpr double summerSea[] = {.51, .59, .58, .47, .42, .46, .48, .51, .57, .57};
constexpr double summerLand[] = {.59, .80, .84, .70, .56, .60, .58, .52, .36, .36};
double read(const double (&row)[10], double lat) {
    const double at = std::clamp(lat / 10, 0., 9.);
    const int k = std::min(int(at), 8);
    return row[k] + (at - k) * (row[k + 1] - row[k]);
}

} // namespace

const char* nameOf(Koppen kind) { return names[size_t(kind)]; }

Koppen classOf(const Year& year) {
    double mean = 0, all = 0, warm = -1e9, cold = 1e9, driest = 1e9, heats[2]{}, half[2]{}, least[2]{1e9, 1e9}, most[2]{};
    int mild = 0;
    for (int m = 0; m < 12; ++m) {
        const double t = year.warmth[m], p = year.rain[m];
        const bool april = m >= 3 && m < 9;
        mean += t / 12, all += p, warm = std::max(warm, t), cold = std::min(cold, t), driest = std::min(driest, p), mild += t > 10;
        heats[april] += t, half[april] += p, least[april] = std::min(least[april], p), most[april] = std::max(most[april], p);
    }
    const bool summer = heats[1] >= heats[0], winter = !summer; // the warmer half
    const auto kind = [](Koppen first, int more) { return Koppen(int(first) + more); };
    const double limit = 10 * (2 * mean + (half[winter] >= .7 * all ? 0 : half[summer] >= .7 * all ? 28 : 14));
    if (all < limit) return kind(all < limit / 2 ? Koppen::BWh : Koppen::BSh, mean < 18);
    if (cold >= 18) return driest >= 60 ? Koppen::Af : driest >= 100 - all / 25 ? Koppen::Am : Koppen::Aw;
    if (warm < 10) return warm > 0 ? Koppen::ET : Koppen::EF;
    bool s = least[summer] < 40 && least[summer] < most[winter] / 3, w = least[winter] < most[summer] / 10;
    if (s && w) (half[summer] > half[winter] ? s : w) = false;
    const int heat = warm >= 22 ? 0 : mild >= 4 ? 1 : 2;
    if (cold > 0) return kind(s ? Koppen::Csa : w ? Koppen::Cwa : Koppen::Cfa, heat);
    return kind(s ? Koppen::Dsa : w ? Koppen::Dwa : Koppen::Dfa, heat == 2 && cold < -38 ? 3 : heat);
}

Year Climate::Place::year() const {
    Year out;
    // Both follow a wave over the year. The share in the warmer half fixes how
    // strong that of the rain is.
    const double a = std::clamp(M_PI * (summer - .5), -1., 1.);
    for (int m = 0; m < 12; ++m) {
        const double wave = std::cos((m - (north ? 6 : 0)) * M_PI / 6);
        out.warmth[m] = warmth + swing / 2 * wave, out.rain[m] = rain / 12 * (1 + a * wave);
    }
    return out;
}

double Climate::Place::spread() const {
    const double takes = std::max(100., 20 * (warmth + 14)); // mm, the limit of an arid climate for rain in summer
    return sea * 4 + (1 - sea) * (4 + 18 * std::exp(-1.5 * rain / takes));
}

Climate::Place Climate::at(const Vec& up, double height) const {
    const double y = std::clamp(up[1], -1., 1.), lat = std::asin(y), lon = std::atan2(-up[2], up[0]), around = std::cos(lat);
    // The air sinks where it has come as far toward the pole as the turning of
    // the ball lets it. That latitude grows as the ball slows (Held and Hou
    // 1980), so the belts are those of the Earth, stretched.
    const double belt = std::min(M_PI / 2, std::abs(lat) * 24 / world.day), y2 = std::pow(std::sin(belt), 2);
    const double west = .5 * std::erfc(-rules::jetOf(y2) / (gusts * M_SQRT2)); // the share of time that the wind blows from there

    // Along the wind, from far away to here, how wet the air is and how much
    // land it has crossed. Over a sea it fills up again.
    constexpr int steps = 18;
    constexpr double first = 50 * km, wider = 1.25;
    double wet = 0, hard = 0, here = 0;
    for (const int side : {-1, 1}) {
        double full = world.inland, land = 1, before = 0, falls = 0;
        for (int k = steps; k >= 0; --k) {
            const double way = first * std::pow(wider, k), away = (way - first) / (wider - 1); // from the stop before, and to here
            const double there = lon + side * away / (Planet::radius * std::max(around, .05));
            const Vec p{around * std::cos(there), y, -around * std::sin(there)};
            const double sea = world.sea ? world.sea(p, way / 2) : 0, high = std::max(0., world.height(p, way / 2)), rise = k < steps ? high - before : 0;
            // Air that rises gets cold and drops its vapor, and sinking air none.
            falls = full * std::max(0., 1 + dries / way * (1 - std::exp(-rise / thick)));
            full *= std::exp(-std::max(0., rise) / thick);
            full += (sea + (1 - sea) * world.inland - full) * (1 - std::exp(-way / dries));
            here = sea;
            land = sea * land * std::exp(-way / dries) + (1 - sea) * (1 - (1 - land) * std::exp(-way / hardens));
            before = high;
        }
        const double share = side < 0 ? west : 1 - west;
        wet += share * falls, hard += share * land;
    }

    Place out;
    out.sea = here, out.north = lat >= 0, out.water = std::string_view(world.falls.name) == "water";
    // Warmth after North, Cahalan and Coakley 1981, and the swing from the
    // measure of Conrad 1946, which is 0 at sea and 100 in the east of Siberia.
    out.warmth = world.mean - world.contrast * (1.5 * y * y - .5) - lapse * std::max(0., height);
    out.swing = (100 * hard + 14) / 1.7 * std::sin(std::abs(lat) + 10 * degree) * world.sun;
    out.rain = read(rainOver, belt / degree) * wet * world.sun * 2.5e6 / world.falls.lift;
    out.summer = (1 - hard) * read(summerSea, belt / degree) + hard * read(summerLand, belt / degree);
    return out;
}

Climate::World Climate::planet(int64_t seed) {
    World out;
    out.height = [planet = Planet(seed)](const Vec& up, double cell) { return planet.height(up, cell); };
    return out;
}

} // namespace parametric

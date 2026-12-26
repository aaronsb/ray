#include "neighborhood.h"
#include <algorithm>
#include <cmath>

namespace neighborhood {
using namespace places;
namespace {
// Stars for each 10,000 cubic parsecs by absolute magnitude, from -6 to 19 and half a
// magnitude to both sides (LeDrew 2001, JRASC 95, 32, table 1). White dwarfs are not in it.
constexpr double count[] = {.0001, .0006, .0029, .013, .05, .25, 1, 3, 5, 12, 17, 29, 30, 32, 33, 42, 70, 90, 127, 102, 102, 127, 102, 51, 22, 13};
constexpr int first = -6;
// How many of them are giants. A free choice that adds up to 5.5 in that volume, between
// the 6.3 of LeDrew's table 2 and the 3.9 of Bovy 2017 (MNRAS 470, 1360, table 2).
constexpr double giants[] = {.45, .45, .45, .45, .45, .45, .45, .45, .25, .12, .05};
// Of giants, by LeDrew's table 2: the class, its share, and between which temperatures it lies.
// Any of these for a giant of any brightness is a free choice.
struct Class { const char* name; double share, cool, hot; };
constexpr Class giantClasses[] = {{"F", .5, 6000, 7500}, {"G", 1.6, 5200, 6000}, {"K", 4, 3900, 5200}, {"M", .25, 3300, 3900}};
// How far stars reach above the plane, in parsecs: they thin out with sech^2(z / 2h). For the
// main sequence by absolute magnitude, for classes A to G (Bovy 2017, table 1). Brighter stars
// are taken to be like class A, and fainter ones like G, since nothing says more here.
constexpr double heights[][2] = {{1.3, 50}, {2.5, 55}, {3, 67}, {3.7, 80}, {4.15, 104}, {4.5, 115}, {4.9, 130}};
constexpr double giantHeight = 150;
// Dust takes so many magnitudes for each 1,000 parsecs. A free choice: with it as many stars
// are visible as the Bright Star Catalogue lists objects, 9,110.
constexpr double dust = 1;
// Temperatures of the main sequence by absolute magnitude (Pecaut and Mamajek 2013, in the
// version of 2022 of their table).
constexpr double temperatures[][2] = {{-5.8, 44900}, {-4.2, 33300}, {-3.9, 31400}, {-3, 26000}, {-1.8, 20600}, {-.85, 15700}, {0, 12300}, {.5, 10700}, {.99, 9700}, {1.35, 8800}, {2.01, 8100}, {2.57, 7220}, {3.37, 6550}, {4.05, 6180}, {4.48, 5930}, {4.8, 5770}, {5.3, 5480}, {5.78, 5270}, {6.5, 4830}, {7.28, 4440}, {8.16, 4100}, {8.8, 3850}, {9.64, 3660}, {10.61, 3470}, {12.1, 3270}, {14.15, 3060}, {16.32, 2810}, {18.6, 2570}, {19.4, 2380}};
// The system lies in the plane, and as far from the center as the Sun (GRAVITY 2021), since
// the numbers above were counted there.
constexpr double toCenter = 8275;

template <size_t n> double along(const double (&table)[n][2], double x) {
    if (x <= table[0][0]) return table[0][1];
    for (size_t k = 1; k < n; ++k)
        if (x <= table[k][0]) return table[k - 1][1] + (table[k][1] - table[k - 1][1]) * (x - table[k - 1][0]) / (table[k][0] - table[k - 1][0]);
    return table[n - 1][1];
}
const char* classOf(double t) { return t >= 30000 ? "O" : t >= 10000 ? "B" : t >= 7500 ? "A" : t >= 6000 ? "F" : t >= 5200 ? "G" : t >= 3900 ? "K" : "M"; } // as tools/system says it
double seen(double absolute, double distance) { return absolute + 5 * std::log10(distance / 10) + dust * distance / 1000; }
double reach(double absolute, double faintest) { // how far away it can still be seen
    double near = 0, far = 1e5;
    for (int k = 0; k < 60; ++k) (seen(absolute, (near + far) / 2) < faintest ? near : far) = (near + far) / 2;
    return far;
}

// Numbers between 0 and 1 that belong to one star, or to the system.
struct Dice {
    std::uint64_t at;
    static std::uint64_t mixed(std::uint64_t x) { x += 0x9e3779b97f4a7c15ull, x = (x ^ x >> 30) * 0xbf58476d1ce4e5b9ull, x = (x ^ x >> 27) * 0x94d049bb133111ebull; return x ^ x >> 31; }
    Dice(std::uint64_t seed, std::uint64_t a, std::uint64_t b) : at(mixed(mixed(mixed(seed ^ 0x6e65696768626f72ull) ^ a) ^ b)) {}
    double operator()() { return double((at = mixed(at)) >> 11) * 0x1p-53; }
};
Vec anywhere(Dice& dice) {
    const double up = 2 * dice() - 1, turn = 2 * places::pi * dice(), flat = std::sqrt(1 - up * up);
    return {flat * std::cos(turn), up, flat * std::sin(turn)};
}
} // namespace

double lux(double magnitude) { return std::pow(10, (-14.18 - magnitude) / 2.5); }

Sky of(std::uint64_t seed, double faintest) {
    Sky sky;
    Dice whole(seed, 0, 0);
    sky.pole = anywhere(whole);
    // At a right angle to it, some way around.
    const auto one = places::unit(places::cross(sky.pole, std::abs(sky.pole[1]) < .9 ? Vec{0, 1, 0} : Vec{1, 0, 0})), other = places::cross(sky.pole, one);
    const double turn = 2 * places::pi * whole();
    sky.center = one * std::cos(turn) + other * std::sin(turn), sky.centerDistance = toCenter;

    for (const bool giant : {false, true})
        for (int bin = 0; bin < int(std::size(count)); ++bin) {
            const double share = bin < int(std::size(giants)) ? giants[bin] : 0, thick = count[bin] / 1e4 * (giant ? share : 1 - share);
            if (thick <= 0) continue;
            const double far = std::max(close, reach(first + bin - .5, faintest));
            // From the inside out, each star some volume further than the one before. So a
            // look for fainter ones finds more behind them, and none of them moves.
            double inside = 0;
            for (std::uint64_t k = 1;; ++k) {
                Dice dice(seed, 1 + 2 * std::uint64_t(bin) + giant, k);
                inside -= std::log(1 - dice()) / thick;
                Star star;
                star.distance = std::cbrt(inside * 3 / (4 * places::pi));
                if (star.distance > far) break;
                star.toward = anywhere(dice);
                star.absolute = first + bin - .5 + dice(), star.magnitude = seen(star.absolute, star.distance), star.giant = giant;
                // The further from the plane, the fewer are there.
                const double height = giant ? giantHeight : along(heights, star.absolute), up = star.distance * places::dot(star.toward, sky.pole), stays = dice();
                if (stays > std::pow(std::cosh(up / (2 * height)), -2) || (star.magnitude > faintest && star.distance > close)) continue;
                if (giant) {
                    double all = 0, at = dice();
                    for (const auto& c : giantClasses) all += c.share;
                    for (const auto& c : giantClasses)
                        if ((at -= c.share / all) < 0 || &c == std::end(giantClasses) - 1) { star.temperature = c.cool + (c.hot - c.cool) * dice(); break; }
                } else star.temperature = along(temperatures, star.absolute);
                star.kind = classOf(star.temperature);
                star.id = (giant ? "g" : "s") + std::to_string(bin + 1) + "-" + std::to_string(k);
                sky.stars.push_back(star);
            }
        }
    std::sort(sky.stars.begin(), sky.stars.end(), [](const Star& a, const Star& b) { return a.magnitude < b.magnitude || (a.magnitude == b.magnitude && a.id < b.id); });
    return sky;
}
} // namespace neighborhood

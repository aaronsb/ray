// Tiles of a whole planet: that they fit around the ball, that all who ask get
// the same, and that the land has the character it should.
#include "land/planet.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>

using parametric::Land;
using parametric::Planet;
using Tile = Planet::Tile;
using Vec = Planet::Vec;
static std::atomic<int> failures{0};
static void check(bool ok, const char* what) {
    if (!ok && ++failures < 20) printf("FAILED: %s\n", what);
}
template <class T> static bool same(const std::vector<T>& a, const std::vector<T>& b) {
    return a.size() == b.size() && (a.empty() || !std::memcmp(a.data(), b.data(), a.size() * sizeof(T)));
}
static Vec sum(const Vec& a, const std::array<float, 3>& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
static Vec minus(const std::array<float, 3>& a, const std::array<float, 3>& b) { return {double(a[0]) - b[0], double(a[1]) - b[1], double(a[2]) - b[2]}; }
static double dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static double gap(const Vec& a, const Vec& b) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }

static void parallel(size_t count, const std::function<void(size_t)>& work) {
    std::atomic<size_t> next{0};
    std::vector<std::thread> pool;
    for (int k = 0; k < 8; ++k)
        pool.emplace_back([&] { for (size_t i; (i = next++) < count;) work(i); });
    for (auto& t : pool) t.join();
}

// Places spread evenly over the ball, on a spiral.
static Vec spread(int k, int count) {
    const double y = 1 - (2 * k + 1.) / count, r = std::sqrt(1 - y * y), a = k * M_PI * (3 - std::sqrt(5.));
    return {r * std::cos(a), y, r * std::sin(a)};
}

struct Made {
    Planet::Ground ground;
    std::vector<Planet::Plant> plants;
    std::vector<Land::Gaussian> forest;
    bool operator==(const Made& o) const {
        return ground.origin == o.ground.origin && same(ground.height, o.ground.height) && same(ground.point, o.ground.point) &&
               same(ground.normal, o.ground.normal) && same(ground.cover, o.ground.cover) && same(ground.color, o.ground.color) &&
               same(plants, o.plants) && same(forest, o.forest);
    }
};
static Made make(const Planet& planet, const Tile& tile) {
    Made m{planet.ground(tile), {}, {}};
    m.plants = planet.plants(m.ground), m.forest = planet.forest(m.ground);
    return m;
}

int main() {
    const Planet planet(1);
    constexpr int n = Land::cells;

    // It stays in its valley, unless someone changes the land.
    const double floor = planet.height(Planet::start, 2);
    const double r = std::sqrt(dot(Planet::start, Planet::start));
    printf("The start lies at %.1f degrees, %.0f m high\n", std::asin(Planet::start[1] / r) * 180 / M_PI, floor);
    check(std::abs(r - Planet::radius - floor) < 5, "the start lies on the ground");
    const auto home = planet.ground(Planet::under(Planet::start, 0));
    check(std::count_if(home.cover.begin(), home.cover.end(), [](auto c) { return c <= Land::Forest3; }) > n * n / 2, "the start lies in a forest");

    // Tiles along all sides of all faces, in all their corners, and inside.
    std::vector<Tile> some;
    int kinds[2]{};
    for (int level = 0; level < Planet::levels; ++level)
        for (int face = 0; face < 6; ++face) {
            const int64_t last = Tile{face, level}.count() - 1, a = last * 5 / 13, b = last * 7 / 9;
            for (const auto& [x, z] : {std::pair{int64_t(0), a}, {last, b}, {b, int64_t(0)}, {a, last}}) some.push_back({face, level, x, z});
            for (int c = 0; c < 4; ++c) some.push_back({face, level, c & 1 ? last : 0, c & 2 ? last : 0});
            some.push_back({face, level, a, b}); // every ninth is an inner one
        }
    std::mutex lock;
    double worst[2][2]{}; // points and normals, inside a face and across an edge
    parallel(some.size(), [&](size_t k) {
        const Tile& t = some[k];
        const Vec o = t.origin();
        check(Planet::under(o, t.level) == t, "a tile lies below its own middle");
        const auto a = planet.ground(t);
        for (int side = 0; side < 4; ++side) {
            const Tile next = t.neighbor(side);
            if (k % 9 < 8 && next.face == t.face) continue; // enough inside
            bool back = false;
            for (int s = 0; s < 4; ++s) back |= next.neighbor(s) == t;
            check(back, "neighbors know each other");
            const auto b = planet.ground(next);
            double far[2]{};
            for (int i = 0; i <= n; ++i) {
                const size_t at = side == 0 ? i * (n + 1) : side == 1 ? i * (n + 1) + n : side == 2 ? i : n * (n + 1) + i;
                double near = 1e30, turn = 0;
                for (int edge = 0; edge < 4; ++edge)
                    for (int j = 0; j <= n; ++j) {
                        const size_t to = edge == 0 ? j * (n + 1) : edge == 1 ? j * (n + 1) + n : edge == 2 ? j : n * (n + 1) + j;
                        const double d = gap(sum(a.origin, a.point[at]), sum(b.origin, b.point[to]));
                        if (d < near) near = d, turn = gap(sum({}, a.normal[at]), sum({}, b.normal[to]));
                    }
                far[0] = std::max(far[0], near), far[1] = std::max(far[1], turn);
            }
            std::lock_guard hold(lock);
            const int across = next.face != t.face;
            ++kinds[across];
            for (int i = 0; i < 2; ++i) worst[across][i] = std::max(worst[across][i], far[i]);
        }
    });
    printf("Shared points are at most %g m apart on %d sides inside faces, %g m on %d sides between faces. Normals: %g and %g\n",
           worst[0][0], kinds[0], worst[1][0], kinds[1], worst[0][1], worst[1][1]);
    check(worst[0][0] < 1e-3 && worst[1][0] < 1e-3, "neighbors share their points");
    check(worst[0][1] < 1e-5 && worst[1][1] < 1e-5, "neighbors share their normals");

    // Steps of the ground beside the edge of a face are like those further in.
    double steps[2]{};
    parallel(some.size(), [&](size_t k) {
        const Tile& t = some[k];
        if (k % 9 == 8 || t.level > 9) return;
        const auto h = planet.ground(t).height;
        for (int side = 0; side < 4; ++side) {
            if (t.neighbor(side).face == t.face) continue;
            const int in = side == 0 ? 1 : side == 1 ? -1 : side == 2 ? n + 1 : -n - 1, along = side < 2 ? n + 1 : 1;
            const int edge = side == 1 ? n : side == 3 ? n * (n + 1) : 0;
            double sum[2]{};
            for (int i = 0; i <= n; ++i)
                for (int j : {0, 1, 40, 41}) {
                    const double d = (h[edge + i * along + (j + 1) * in] - h[edge + i * along + j * in]) / t.cell();
                    sum[j >= 40] += d * d;
                }
            std::lock_guard hold(lock);
            for (int j = 0; j < 2; ++j) steps[j] += sum[j];
        }
    });
    printf("Slopes across the edges of faces are %.2f times those further in\n", std::sqrt(steps[0] / steps[1]));
    check(steps[0] < 1.4 * steps[1], "the land goes on across the edge of a face");

    // Threads take the tiles in turn, all from one Planet.
    std::vector<Tile> tiles;
    for (size_t k = 0; k < some.size(); k += 10) tiles.push_back(some[k]);
    std::vector<Made> one, many(tiles.size());
    for (const auto& t : tiles) one.push_back(make(planet, t));
    std::atomic<bool> again{true};
    parallel(tiles.size(), [&](size_t k) {
        many[k] = make(planet, tiles[k]);
        if (!(make(planet, tiles[k]) == many[k])) again = false;
    });
    const bool threads = one == many;
    check(again, "a tile is the same twice");
    check(threads, "threads make the same tiles");

    // The character of the land.
    constexpr int places = 2000;
    std::vector<std::array<double, 7>> found(places); // height, its square, and shares of forest, meadow, field, rock and snow
    std::array<std::array<double, 5>, 3> coarse{};
    std::vector<std::array<double, 2>> range(places);
    parallel(places, [&](size_t k) {
        const Vec p = spread(int(k), places);
        const auto shares = [&](const Planet::Ground& g) {
            std::array<double, 5> s{};
            for (auto c : g.cover) s[c <= Land::Forest3 ? 0 : c <= Land::Meadow1 ? 1 : c == Land::Field ? 2 : c <= Land::Rock1 ? 3 : 4] += 1. / g.cover.size();
            return s;
        };
        const auto g = planet.ground(Planet::under(p, 0));
        const auto s = shares(g);
        double mean = 0, square = 0;
        for (float y : g.height) mean += y / g.height.size(), square += double(y) * y / g.height.size();
        found[k] = {mean, square, s[0], s[1], s[2], s[3], s[4]};
        range[k] = {g.low, g.high};
        // The same place on coarser ground, with the cells around it.
        for (int i = 0; i < 3 && k % 8 == 0; ++i) {
            const auto wide = shares(planet.ground(Planet::under(p, 4 + 4 * i)));
            std::lock_guard hold(lock);
            for (int j = 0; j < 5; ++j) coarse[i][j] += wide[j] / (places / 8);
        }
    });
    std::array<double, 7> mean{};
    double low = 1e30, high = -1e30;
    for (int k = 0; k < places; ++k) {
        for (int i = 0; i < 7; ++i) mean[i] += found[k][i] / places;
        low = std::min(low, range[k][0]), high = std::max(high, range[k][1]);
    }
    printf("Height %.0f m on average, spread %.0f m, from %.0f to %.0f m\n", mean[0], std::sqrt(mean[1] - mean[0] * mean[0]), low, high);
    printf("Forest %.1f%%, meadow %.1f%%, field %.1f%%, rock %.1f%%, snow %.1f%%\n", 100 * mean[2], 100 * mean[3], 100 * mean[4], 100 * mean[5], 100 * mean[6]);
    for (int i = 0; i < 3; ++i)
        printf("  on tiles of level %d: %.1f, %.1f, %.1f, %.1f, %.1f\n", 4 + 4 * i, 100 * coarse[i][0], 100 * coarse[i][1], 100 * coarse[i][2], 100 * coarse[i][3], 100 * coarse[i][4]);
    check(low > 4 && low < 100 && high > 2500 && high < 4500, "heights are those of a planet without seas");
    check(mean[2] > .6 && mean[2] < .7 && mean[3] + mean[4] > .2 && mean[3] + mean[4] < .3 && mean[4] > .05, "most land is forest, and much is open");
    check(mean[5] > .025 && mean[5] < .07 && mean[6] > .025 && mean[6] < .06, "some land is too steep or too high for plants");
    for (const auto& c : coarse)
        for (int j = 0; j < 5; ++j) check(std::abs(c[j] - mean[j + 2]) < .02, "wide cells have the covers of small ones");

    // Mountains have no folds: where the slope turns, it takes some cells.
    // Two sides as steep as 45 degrees that met in a line would be a jump of 2.
    // Such wide cells tell where mountains are, but not where their crests are.
    std::vector<Vec> mountains;
    for (int k = 0; k < 4000; ++k)
        if (const Vec p = spread(k, 4000); planet.height({p[0] * Planet::radius, p[1] * Planet::radius, p[2] * Planet::radius}, 32768) > 1200) mountains.push_back(p);
    printf("Jumps of the slope between cells on %zu mountains, and shifts to the next level:\n", mountains.size());
    for (int level = 0; level < 8; ++level) {
        std::vector<float> jumps;
        double shift[3]{}; // mean, mean square, and the most on a tile, in cells of this level
        parallel(mountains.size(), [&](size_t k) {
            const Tile t = Planet::under(mountains[k], level + 1);
            const auto wide = planet.ground(t), fine = planet.ground(t.child(int(k % 4)));
            std::vector<float> own;
            double sum = 0, square = 0;
            const double c = fine.tile.cell();
            const auto& h = fine.height;
            for (int j = 1; j < n; ++j)
                for (int i = 1; i < n; ++i) {
                    const size_t at = size_t(j) * (n + 1) + i;
                    own.push_back(float(std::max(std::abs(h[at - 1] + h[at + 1] - 2. * h[at]), std::abs(h[at - n - 1] + h[at + n + 1] - 2. * h[at])) / c));
                }
            for (int j = 0; j <= n; j += 2)
                for (int i = 0; i <= n; i += 2) {
                    const int x = i / 2 + (k & 1 ? n / 2 : 0), z = j / 2 + (k & 2 ? n / 2 : 0);
                    const double d = (h[size_t(j) * (n + 1) + i] - wide.height[size_t(z) * (n + 1) + x]) / c;
                    sum += d / (33 * 33), square += d * d / (33 * 33);
                }
            std::lock_guard hold(lock);
            jumps.insert(jumps.end(), own.begin(), own.end());
            shift[0] += sum / double(mountains.size()), shift[1] += square / double(mountains.size()), shift[2] = std::max(shift[2], std::abs(sum));
        });
        const auto above = [&](double share) {
            const auto at = jumps.begin() + ptrdiff_t(double(jumps.size()) * (1 - share));
            std::nth_element(jumps.begin(), at, jumps.end());
            return double(*at);
        };
        const double some = above(.01), few = above(.001);
        printf("  level %d: 1%% above %.2f, .1%% above %.2f; %+.3f cells on average, %.2f as a root mean square, %.2f on the worst tile\n", level, some, few, shift[0], std::sqrt(shift[1]), shift[2]);
        check(some < 1 && few < 1.7, "crests are round");
        check(std::abs(shift[0]) < .1 && std::sqrt(shift[1]) < .5, "levels show the same mountains");
    }

    // Heights of single places are those of the tiles.
    for (size_t k = 0; k < some.size(); k += 7) {
        const auto g = planet.ground(some[k]);
        const Vec p = sum(g.origin, g.point[9 * (n + 1) + 5]);
        check(std::abs(planet.height(p, some[k].cell()) - g.height[9 * (n + 1) + 5]) < .01 + some[k].cell() / 1000, "a tile holds the height of the place");
    }

    // Plants stand on their tile, upright, and are the same from afar.
    double woods = 0, trees = 0, under = 0, most = 0, leaves[2]{};
    int homes = 0, full = 0;
    std::vector<Tile> fours;
    for (int k = 0; k < 80; ++k) fours.push_back(Planet::under(spread(k, 80), 2));
    for (const auto& t : some)
        if (t.level == 2 && t.face < 3) fours.push_back(t);
    parallel(fours.size(), [&](size_t k) {
        const auto wide = planet.ground(fours[k], true);
        const auto far = planet.plants(wide);
        std::vector<Planet::Plant> near;
        std::vector<Vec> places;
        size_t leafy = 0;
        for (int i = 0; i < 16; ++i) {
            const auto ground = planet.ground(fours[k].child(i / 4).child(i % 4), true);
            const auto& t = ground.tile;
            const auto plants = planet.plants(ground);
            const auto grown = std::find_if(plants.begin(), plants.end(), [](const auto& p) { return p.model >= 27; }) - plants.begin();
            for (size_t j = 0; j < plants.size(); ++j) {
                const auto& p = plants[j];
                const Vec place = sum(ground.origin, p.at);
                const double r = dot(place, place);
                const auto to = Planet::axes(t.face, p);
                const Vec x = sum({}, to[0]), y = sum({}, to[1]), z = sum({}, to[2]);
                const Vec xy{x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0]};
                check(dot(place, y) / std::sqrt(r) > 1 - 1e-6 && std::abs(dot(x, x) - 1) < 1e-5 && gap(xy, z) < 1e-5, "plants stand upright");
                const Tile below = Planet::under(place, 0); // on a border, a float may round it across
                check(below == t || below == t.neighbor(0) || below == t.neighbor(1) || below == t.neighbor(2) || below == t.neighbor(3), "plants stay on their tile");
                check((p.model < 27) == (int64_t(j) < grown), "trees come first");
                if (p.model < 27) near.push_back(p), places.push_back(place), leafy += Land::models()[p.model].leaves > 0;
            }
            const bool forest = std::all_of(ground.cover.begin(), ground.cover.end(), [](auto c) { return c == Land::Soil; });
            const auto& q = ground.point;
            const Vec e = minus(q[n], q[0]), f = minus(q[n * (n + 1)], q[0]);
            const Vec up = sum({}, near.empty() ? std::array<float, 3>{} : near.back().up);
            std::lock_guard hold(lock);
            ++homes, full += grown == Land::mostTrees, most = std::max(most, double(grown));
            if (!forest || near.empty()) continue;
            woods += std::abs(up[0] * (f[1] * e[2] - f[2] * e[1]) + up[1] * (f[2] * e[0] - f[0] * e[2]) + up[2] * (f[0] * e[1] - f[1] * e[0]));
            trees += double(grown), under += double(plants.size() - size_t(grown));
        }
        // The same trees in another order. Heights differ, since the ground is
        // coarser from afar.
        check(near.size() == far.size() && planet.forest(wide).size() == 3 * leafy, "distant trees are as many as whole ones");
        for (const auto& p : far) {
            const Vec at = sum(wide.origin, p.at);
            bool found = false;
            for (size_t j = 0; j < near.size() && !found; ++j) {
                if (near[j].model != p.model || near[j].turn != p.turn || near[j].scale != p.scale) continue;
                const Vec d{at[0] - places[j][0], at[1] - places[j][1], at[2] - places[j][2]};
                const double rise = dot(d, sum({}, p.up));
                found = dot(d, d) - rise * rise < 1e-4;
            }
            check(found, "distant trees stand where whole trees do");
        }
    });
    printf("%.4f trees and %.4f small plants per square meter of forest, at most %.0f trees on a tile, %d of %d tiles are full\n",
           trees / woods, under / woods, most, full, homes);
    check(std::abs(trees / woods - .029) < .003 && std::abs(under / woods - .07) < .005, "forest is as dense as it should be");
    check(most <= Land::mostTrees, "a tile holds no more trees than it says");

    // Stands have the leaves and colors of the trees they stand for, and both
    // are upright where they grow.
    std::vector<Tile> eights;
    for (int k = 0; k < 64; ++k) eights.push_back(Planet::under(spread(k, 64), 3));
    for (const auto& t : some)
        if (t.level == 3) eights.push_back(t);
    double off[2]{};
    parallel(eights.size(), [&](size_t k) {
        const auto add = [&](const Tile& t, std::array<double, 4>& s) {
            const auto ground = planet.ground(t);
            for (const auto& g : planet.forest(ground)) {
                s[3] += g.area;
                for (int i = 0; i < 3; ++i) s[i] += g.area * Land::forestColors[int(g.kind) - 1][i];
                const Vec p = sum(ground.origin, {g.at[0], g.at[1], g.at[2]});
                const double r = std::sqrt(dot(p, p));
                const Vec u{p[0] / r, p[1] / r, p[2] / r};
                const float* m = g.shape;
                // A stand is a slab along the ground plus a height along up.
                // Without the height, nothing is left across the slab.
                const Vec mu{m[0] * u[0] + m[1] * u[1] + m[2] * u[2], m[1] * u[0] + m[3] * u[1] + m[4] * u[2], m[2] * u[0] + m[4] * u[1] + m[5] * u[2]};
                const double high = dot(mu, u);
                if (t.level < 3) check(high > 0 && std::abs(dot(mu, mu) - high * high) < 1e-4 * high * high, "distant trees are upright");
                else check(high > 0 && m[0] > 0 && m[3] > 0 && m[5] > 0 && double(m[0]) * m[3] >= double(m[1]) * m[1], "stands have a shape");
            }
        };
        std::array<double, 4> stands{}, single{};
        add(eights[k], stands);
        for (int i = 0; i < 4; ++i) add(eights[k].child(i), single);
        std::lock_guard hold(lock);
        leaves[0] += stands[3], leaves[1] += single[3];
        if (single[3] < eights[k].size() * eights[k].size()) return; // little forest
        off[0] = std::max(off[0], std::abs(stands[3] / single[3] - 1));
        for (int i = 0; i < 3; ++i) off[1] = std::max(off[1], std::abs(stands[i] / stands[3] / (single[i] / single[3]) - 1));
    });
    printf("Stands against trees, %zu tiles: leaf area %+.1f%% in all, %.1f%% on the worst, color %.1f%%\n", eights.size(), 100 * (leaves[0] / leaves[1] - 1), 100 * off[0], 100 * off[1]);
    check(std::abs(leaves[0] / leaves[1] - 1) < .03 && off[0] < .15 && off[1] < .15, "stands match their trees");

    // Up to level 2 whole trees stand on soil, and coarser ground is green in
    // their place. In a clearing it has to look like soil as well, and in
    // forest of the usual density it stays green.
    const auto greenOf = [](const std::array<float, 3>& c) { // 0 for soil, about 1 for forest
        const auto &soil = Land::coverColors[Land::Soil], &leaf = Land::coverColors[Land::Forest0];
        double a = 0, b = 0;
        for (int i = 0; i < 3; ++i) a += (c[i] - soil[i]) * (leaf[i] - soil[i]), b += (leaf[i] - soil[i]) * (leaf[i] - soil[i]);
        return a / b;
    };
    struct Seen { double cells = 0, green = 0; std::array<double, 3> color{}; };
    std::array<std::array<Seen, 3>, 3> ground{}; // of level 3 to 5: clearings, dense forest, all
    parallel(400, [&](size_t k) {
        const Tile t = Planet::under(spread(int(k), 400), 5);
        const auto large = planet.ground(t);
        if (!std::all_of(large.cover.begin(), large.cover.end(), [](auto c) { return c <= Land::Forest3; })) return;
        // How much of each cell of 16 m lies under crowns, seen on a grid of 2 m.
        constexpr int n = 4 * Land::cells, fine = 8;
        std::vector<char> under(size_t(n) * fine * n * fine);
        for (int i = 0; i < 64; ++i) {
            const Tile s{t.face, 2, 8 * t.x + i % 8, 8 * t.z + i / 8};
            const auto land = planet.ground(s, true);
            for (const auto& p : planet.plants(land)) {
                const auto in = Planet::within(sum(land.origin, p.at), t);
                const double r = Land::models()[p.model].crown * p.scale / 2, x = in[0] / 2, z = in[1] / 2;
                for (int b = std::max(0, int(z - r)); b <= std::min(n * fine - 1, int(z + r)); ++b)
                    for (int a = std::max(0, int(x - r)); a <= std::min(n * fine - 1, int(x + r)); ++a)
                        if (std::hypot(a + .5 - x, b + .5 - z) < r) under[size_t(b) * n * fine + a] = 1;
            }
        }
        std::vector<double> covered(size_t(n) * n);
        for (size_t a = 0; a < under.size(); ++a) covered[a / (n * fine) / fine * n + a % (n * fine) / fine] += under[a] / double(fine * fine);
        for (int level = 3; level <= 5; ++level) {
            const int across = 1 << (5 - level), cell = 1 << (level - 3); // tiles in this one, cells of 16 m in one
            for (int i = 0; i < across * across; ++i) {
                const auto land = level == 5 ? large : planet.ground({t.face, level, across * t.x + i % across, across * t.z + i / across});
                std::lock_guard hold(lock);
                for (int j = 0; j < Land::cells * Land::cells; ++j) {
                    const int x = (i % across * Land::cells + j % Land::cells) * cell, z = (i / across * Land::cells + j / Land::cells) * cell;
                    double share = 0;
                    for (int b = 0; b < cell; ++b) for (int a = 0; a < cell; ++a) share += covered[size_t(z + b) * n + x + a] / (cell * cell);
                    for (const int kind : {share < .1 ? 0 : share > .7 ? 1 : 2, 2}) {
                        auto& to = ground[level - 3][kind];
                        ++to.cells, to.green += greenOf(land.color[j]);
                        for (int c = 0; c < 3; ++c) to.color[c] += land.color[j][c];
                        if (kind == 2) break;
                    }
                }
            }
        }
    });
    for (int level = 3; level <= 5; ++level) {
        printf("Green of the ground at level %d, 0 for soil and 1 for forest:", level);
        for (int k = 0; k < 3; ++k) {
            const auto& g = ground[level - 3][k];
            printf(" %s %.2f (%.0f cells, color %.3f %.3f %.3f)", k == 0 ? "clearings" : k == 1 ? "dense" : "all", g.green / g.cells, g.cells, g.color[0] / g.cells, g.color[1] / g.cells, g.color[2] / g.cells);
        }
        printf("\n");
        const auto green = [&](int k) { return ground[level - 3][k].green / ground[level - 3][k].cells; };
        check(ground[level - 3][0].cells > 1000 && green(0) < (level < 5 ? .3 : .5), "clearings show their soil on coarse ground");
        check(green(1) > .93 && green(2) > .8, "coarse ground below dense forest is green");
    }

    // Cells of 256 m and more hold clearings and dense forest alike, and keep the
    // green of the forest. No kind of forest has more than .036 of blue, and a
    // cell with an eighth of anything else has .039, so soil would lie between.
    std::atomic<int> pure{0}, soiled{0};
    parallel(300, [&](size_t k) {
        for (const auto& c : planet.ground(Planet::under(spread(int(k), 300), 7 + int(k % 3))).color) pure += c[2] < .0361f, soiled += c[2] >= .0361f && c[2] < .0389f;
    });
    printf("Cells of 256 m and more: %d all forest, %d with some soil\n", pure.load(), soiled.load());
    check(pure > 10000 && !soiled, "wide cells keep the green of the forest");

    // Not checked, since other programs may keep the processor busy.
    printf("Milliseconds for ground, plants and distant forest, on average and at most:\n");
    for (int level : {0, 2, 5, 10, Planet::levels - 1}) {
        double mean[3]{}, slow[3]{};
        const auto clock = [&](int i, auto&& work) {
            const auto start = std::chrono::steady_clock::now();
            auto out = work();
            const double t = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            mean[i] += t / 24, slow[i] = std::max(slow[i], t);
            return out;
        };
        for (int k = 0; k < 24; ++k) {
            const Tile t = Planet::under(spread(k, 24), level);
            const auto ground = clock(0, [&] { return planet.ground(t); });
            clock(1, [&] { return planet.plants(ground); });
            clock(2, [&] { return planet.forest(ground); });
        }
        printf("  level %2d: %.1f %.1f   %.1f %.1f   %.1f %.1f\n", level, mean[0], slow[0], mean[1], slow[1], mean[2], slow[2]);
    }
    printf(failures ? "%d checks failed\n" : "Planet: all checks passed\n", failures.load());
    return failures != 0;
}

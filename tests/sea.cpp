// A planet with a sea: that so much of it is under water as was asked for, that
// nothing else has changed, and that places know their water.
#include "land/world_map.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <thread>
#include <unistd.h>

using parametric::Climate;
using parametric::Land;
using parametric::Planet;
using parametric::WorldMap;
using Vec = Planet::Vec;
static std::atomic<int> failures{0};
static void check(bool ok, const char* what) {
    if (!ok && ++failures < 20) printf("FAILED: %s\n", what);
}
static void parallel(int count, const std::function<void(int)>& work) {
    std::atomic<int> next{0};
    std::vector<std::thread> pool;
    for (int k = 0; k < 8; ++k)
        pool.emplace_back([&] { for (int i; (i = next++) < count;) work(i); });
    for (auto& t : pool) t.join();
}
// Places spread evenly over the ball.
static Vec spread(int k, int count) {
    const double y = 1 - (2 * k + 1.) / count, r = std::sqrt(1 - y * y), a = k * M_PI * (3 - std::sqrt(5.));
    return {r * std::cos(a), y, r * std::sin(a)};
}
static double wetShare(const Planet& planet) {
    constexpr int count = 7000;
    std::atomic<int> wet{0};
    parallel(count, [&](int k) { wet += planet.water(spread(k, count), 32, false).wet(); });
    return double(wet) / count;
}
static Vec cross(const Vec& a, const Vec& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
static Vec unitOf(const Vec& v) {
    const double n = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    return {v[0] / n, v[1] / n, v[2] / n};
}
// How far from the center of the ball a point of a tile lies.
template <class Small> static double heightOf(const Small& at, const Vec& origin) { return std::hypot(at[0] + origin[0], at[1] + origin[1], at[2] + origin[2]); }
static bool rock(Land::Cover c) { return c == Land::Rock0 || c == Land::Rock1; }

int main() {
    const Planet dry(1), sea(1, .6);
    const double level = sea.seaLevel();
    printf("60 %% of the planet lie below %.0f m\n", level);

    // The share that was asked for.
    check(std::abs(wetShare(sea) - .6) < .01, "60 % are under water");
    check(std::abs(wetShare(Planet(2, .3)) - .3) < .01, "30 % of another planet are under water");
    check(Planet(1, .3).seaLevel() < level && level < Planet(1, .9).seaLevel(), "more water stands higher");
    check(wetShare(Planet(1, 1)) == 1 && Planet(1, 1).seaLevel() == 0, "a continuous ocean covers the sphere at the surface datum");
    check(Planet(1, .6).seaLevel() == level, "the level is the same twice");
    for (const Planet& p : {dry, Planet(1, 0), Planet(1, -1)}) {
        const auto w = p.water(Planet::start, 2);
        check(p.seaLevel() == Planet::none && !w.wet() && w.level == Planet::none && w.shore < -1e8, "without a sea there is no water");
    }

    // Sea and lakes are one list, the sea first. Lakes lie around the start, and
    // places know the water of both.
    {
        parametric::PlanetSpec spec;
        spec.lakes = {{1520, -3000, 450, 25, -1, "water"}, {-4000, 900, 200, 5, 300, "oil"}};
        const Planet two = planetOf(spec);
        const auto bodies = two.bodies();
        check(dry.bodies().empty() && sea.bodies().size() == 1 && sea.bodies()[0].radius == 0 && sea.bodies()[0].level == level, "a sea goes all around");
        check(bodies.size() == 2 && bodies[0].radius == 450 && bodies[1].liquid == "oil" && bodies[1].level == 300, "lakes keep their order and their liquid");
        check(two.home() == Planet::start && two.seaLevel() == Planet::none, "lakes move no start and make no sea");
        const auto w = two.water(bodies[0].middle, 2);
        check(w.wet() && w.level == bodies[0].level && std::abs(w.depth - 25) < 6 && w.shore > 250 && w.shore < 700, "the middle of a lake is wet and far from the shore");
        check(!two.water(Planet::start, 2, false).wet() && two.height(Planet::start, 2) == dry.height(Planet::start, 2), "the start is dry and the ground there is the same");
        // Tiles beside a lake share the heights of their common edge, also where
        // only one of them reaches into what the lake changes, and no water of a
        // lake lies further out than its surface may be.
        for (const auto& [x, z, r, depth] : {std::array{1520., -3000., 450., 25.}, {-4000., 900., 200., 5.}, {6000., 5000., 1500., 60.}}) {
            parametric::PlanetSpec one;
            one.lakes = {{x, z, r, depth, -1, "water"}};
            const Planet with = planetOf(one);
            const auto lake = with.bodies()[0];
            constexpr int n = Planet::cells, side = n + 1;
            const int level = r > 1000 ? 3 : r > 300 ? 1 : 0, wide = int(3.6 * r / Planet::Tile{0, level, 0, 0}.size()) + 1, across = 2 * wide + 1;
            const auto middle = Planet::under(lake.middle, level);
            std::vector<Planet::Ground> tiles(size_t(across) * across);
            parallel(across * across, [&](int k) {
                auto tile = middle;
                tile.x += k % across - wide, tile.z += k / across - wide;
                tiles[size_t(k)] = with.ground(tile);
            });
            double step = 0;
            for (int j = 0; j < across; ++j)
                for (int i = 0; i < across; ++i)
                    for (int k = 0; k <= n; ++k) {
                        const auto& a = tiles[size_t(j) * across + i].height;
                        if (i + 1 < across) step = std::max<double>(step, std::abs(a[size_t(k) * side + n] - tiles[size_t(j) * across + i + 1].height[size_t(k) * side]));
                        if (j + 1 < across) step = std::max<double>(step, std::abs(a[size_t(n) * side + k] - tiles[size_t(j + 1) * across + i].height[size_t(k)]));
                    }
            check(step == 0, "tiles beside a lake meet at their edges");
        }
        // Many lakes, each asked just outside of where its surface has to end.
        {
            std::atomic<int> beyond{0};
            parallel(60, [&](int k) {
                parametric::PlanetSpec one;
                const double turn = k * 2.4, far = 1500 + 700. * k;
                one.lakes = {{far * std::cos(turn), far * std::sin(turn), 60. + 23 * k, 10, -1, "water"}};
                const Planet with = planetOf(one);
                const auto lake = with.bodies()[0];
                const Vec a = unitOf(cross(lake.middle, std::abs(lake.middle[1]) < .9 ? Vec{0, 1, 0} : Vec{1, 0, 0})), b = cross(lake.middle, a);
                for (int i = 0; i < 128; ++i) {
                    const double t = i * 2 * M_PI / 128, off = 1.305 * lake.radius / Planet::radius;
                    Vec at;
                    for (int c = 0; c < 3; ++c) at[c] = lake.middle[c] + (a[c] * std::cos(t) + b[c] * std::sin(t)) * off;
                    if (with.water(unitOf(at), 2, false).depth > .01) ++beyond;
                }
            });
            check(beyond == 0, "no water of a lake lies beyond its reach");
        }
        spec.sea = .6, spec.seaOf = "oil", spec.lakes.resize(1);
        const auto both = planetOf(spec).bodies();
        check(both.size() == 2 && both[0].radius == 0 && both[0].level == level && both[0].liquid == "oil" && both[1].radius == 450, "the sea comes first");
        spec.ice = std::array<float, 3>{.62f, .7f, .78f};
        const auto frozen = planetOf(spec);
        const auto liquid = frozen.bodies();
        check(frozen.seaLevel() == level && liquid.size() == 1 && liquid.front().radius == 450, "ice keeps the sea level and only the lake reflects");
    }

    // The land stays, down to the last bit, and what grows on it too.
    std::atomic<int> under{0}, above{0}, coasts{0}, gravel{0}, stones{0};
    parallel(700, [&](int k) {
        const auto tile = Planet::under(spread(k, 700), k % 10);
        const auto a = dry.ground(tile), b = sea.ground(tile);
        check(a.height == b.height && a.point == b.point && a.normal == b.normal, "the ground is the same with a sea");
        const auto trees = sea.plants(b);
        const auto stands = sea.forest(b);
        for (const auto& t : trees) check(heightOf(t.at, b.origin) > Planet::radius + level - 1.5, "nothing grows under water"); // on ground of 8 m cells
        for (const auto& g : stands) check(heightOf(g.at, b.origin) > Planet::radius + level - 1, "no forest stands under water");
        const auto top = sea.surface(tile);
        // Forest would grow at many of these places. Where it is thin, coarse
        // ground shows soil, but never in place of gravel and stones.
        for (size_t c = 0; tile.level > 2 && c < b.cover.size(); ++c) {
            const size_t at = c / Planet::cells * (Planet::cells + 1) + c % Planet::cells;
            const double y = (double(b.height[at]) + b.height[at + 1] + b.height[at + Planet::cells + 1] + b.height[at + Planet::cells + 2]) / 4;
            if (y > level + 1) continue;
            y > level ? ++gravel : ++stones;
            check(rock(b.cover[c]) && b.color[c] == Land::coverColors[b.cover[c]], "a shore has the color of gravel and stones");
            // Water of any depth lies between two colors.
            if (y < level - 1) check(std::abs(top.color[c][2] - (.095 + .085 / .082 * (top.color[c][0] - .018))) < 1e-4, "nothing shows through the color of the water");
        }
        if (b.high < level - 5) {
            ++under;
            check(std::all_of(b.cover.begin(), b.cover.end(), rock), "the ground under water is stones");
            check(trees.empty() && stands.empty(), "a tile under water is bare");
        } else if (b.low > level + 5) {
            ++above;
            check(a.cover == b.cover && a.color == b.color && dry.plants(a).size() == trees.size(), "land above the water is as it was");
        } else {
            ++coasts;
        }
    });
    printf("%d tiles under water, %d above, %d with a coast\n", int(under), int(above), int(coasts));
    check(under > 100 && above > 100 && coasts > 100, "there are tiles of all kinds");
    printf("%d coarse cells on a shore, and %d under water\n", int(gravel), int(stones));
    check(gravel > 200 && stones > 10000, "there are shores to look at");

    // The water at a place, and the way to its shore.
    std::vector<double> ratio(200);
    parallel(200, [&](int k) {
        const Vec up = spread(k, 200);
        const double cell = 32;
        const auto w = sea.water(up, cell);
        check(std::abs(w.depth - (level - sea.height(up, cell))) < 1e-9 && w.level == level, "the depth goes from the level to the ground");
        check(w.wet() == (w.shore > 0) && w.shore != 0, "the shore has the sign of the water");
        // Something else lies there, and not much closer: look along other
        // directions than it did.
        const auto other = [&](double far) {
            const Vec side = cross(up, std::abs(up[1]) < .9 ? Vec{0, 1, 0} : Vec{1, 0, 0}), out = cross(up, side);
            const double r = std::hypot(side[0], side[1], side[2]), a = far / Planet::radius;
            for (int i = 0; i < 90; ++i) {
                const double t = 2 * M_PI * i / 90;
                Vec p;
                for (int j = 0; j < 3; ++j) p[j] = up[j] * std::cos(a) + (side[j] * std::cos(t) + out[j] * std::sin(t)) / r * std::sin(a);
                if (sea.water(p, std::max(cell, far / 16), false).wet() != w.wet()) return true;
            }
            return false;
        };
        const double far = std::abs(w.shore);
        check(other(1.1 * far) || other(1.2 * far) || other(1.3 * far), "there is a shore where it says");
        double r = 2 * cell;
        while (r < far && !other(r)) r *= 1.15;
        ratio[k] = far / r;
    });
    std::sort(ratio.begin(), ratio.end());
    printf("The way to the shore against a finer search: %.2f for half of all places, %.2f for three quarters, %.2f for nine of ten\n", ratio[100], ratio[150], ratio[180]);
    check(ratio[100] < 1.03 && ratio[150] < 1.15, "most shores are the closest ones");

    // As a map, for the climate and for other tools. Heights count from the sea.
    const auto map = std::make_shared<const WorldMap>(sea);
    const auto world = worldFrom(map);
    double wet = 0, far = 0;
    for (int k = 0; k < 4000; ++k) {
        const Vec up = spread(k, 4000);
        wet += world.sea(up, 30000) / 4000, far += std::abs(world.height(up, 0) - (sea.height(up, 25000) - level)) / 4000;
    }
    printf("The map has %.1f %% of sea, and its heights are off by %.0f m on average\n", 100 * wet, far);
    check(std::abs(wet - .6) < .04 && far < 40, "the map has the sea and the heights of the planet");
    const std::string path = (std::filesystem::temp_directory_path() / ("ray-sea-" + std::to_string(getpid()) + ".map")).string();
    map->save(path);
    const WorldMap back(path);
    bool same = true;
    for (int k = 0; k < 500; ++k)
        for (const char* field : {"height", "sea"}) same &= back.read(field, spread(k, 500), k * 1000.) == map->read(field, spread(k, 500), k * 1000.);
    check(same, "a map that was saved comes back");
    std::filesystem::remove(path);
    check(!worldFrom(dry).sea && worldFrom(dry).height(spread(5, 9), 64) == dry.height(spread(5, 9), 64), "a dry planet is a world without a sea");

    // The sea makes a planet wetter and its seasons milder.
    const Climate with(world), without(worldFrom(dry));
    double rain[2]{}, swing[2]{};
    for (int k = 0; k < 300; ++k)
        for (int i = 0; i < 2; ++i) {
            const auto p = (i ? with : without).at(spread(k, 300));
            rain[i] += p.rain / 300, swing[i] += p.swing / 300;
        }
    printf("Rain goes from %.0f to %.0f mm, and the swing of the year from %.0f to %.0f degrees\n", rain[0], rain[1], swing[0], swing[1]);
    check(rain[1] > 1.4 * rain[0] && swing[1] < .6 * swing[0], "with a sea it is wetter and milder");

    // What a tile costs, dry and with a sea. The best of some rounds.
    double cost[2]{1e9, 1e9};
    for (int round = 0; round < 6; ++round)
        for (int i = 0; i < 2; ++i) {
            const auto from = std::chrono::steady_clock::now();
            for (int k = 0; k < 60; ++k) (i ? sea : dry).ground(Planet::under(spread(k, 60), k % 12));
            cost[i] = std::min(cost[i], std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count() / 60);
        }
    printf("The ground of a tile takes %.2f ms, and %.2f with a sea\n", cost[0], cost[1]);
    if (failures) return printf("%d failed\n", int(failures)), 1;
    printf("sea ok\n");
}

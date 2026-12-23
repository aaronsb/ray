// Tiles of the landscape: the same as Python, and the same for all who ask.
#include "land/land.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <thread>
#include <tuple>

using parametric::Land;
static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) printf("FAILED: %s\n", what), ++failures;
}
template <class T> static bool same(const std::vector<T>& a, const std::vector<T>& b) {
    return a.size() == b.size() && !std::memcmp(a.data(), b.data(), a.size() * sizeof(T));
}

struct Made {
    Land::Ground ground;
    std::vector<Land::Plant> plants;
    std::vector<Land::Gaussian> forest;
    bool operator==(const Made& o) const {
        return same(ground.height, o.ground.height) && same(ground.normal, o.ground.normal) && same(ground.cover, o.ground.cover) &&
               same(plants, o.plants) && same(forest, o.forest);
    }
};
static Made make(const Land& land, const Land::Tile& tile) {
    Made m{land.ground(tile), {}, {}};
    if (tile.level == 0) m.plants = land.plants(m.ground);
    m.forest = land.forest(m.ground);
    return m;
}

// terrain.Terrain(seed).height(x, z, cell=cell)[0]
static const struct { int64_t seed; double x, z, cell, y; } references[] = {
    {1, 0, 0, 2, 420.0626072534745},
    {1, -60, 760, 2, 454.2817483096668},
    {1, 50.5, 340.25, 2, 435.08150436237804},
    {1, -1400, 300, 4, 558.0056978694946},
    {1, 2500, -2100, 4, 213.30601101182089},
    {1, 4300, 900, 8, 12.652219986669088},
    {1, -9000, -14000, 16, 280.7300576974261},
    {1, 17000, 3000, 32, 64.85395077779344},
    {1, -31000, 12000, 2, 2253.308696844985},
    {1, 8000, -47000, 2, 823.7584205248573},
    {1, -22000, -55000, 256, 911.0561568271586},
    {1, 59000, 9000, 2048, 821.7628869742672},
    {7, 1200, -3000, 2, 341.8894974104762},
    {-1, 20000, -30000, 2, 1077.2293478370325},
    {123456789012, -40000, -41000, 64, 1228.7916698306},
};

int main() {
    for (const auto& r : references) check(std::abs(Land(r.seed).height(r.x, r.z, r.cell) - r.y) < 1e-6, "heights agree with Python");

    const Land land(1);
    constexpr int n = Land::cells;
    std::vector<Land::Tile> tiles;
    for (int level = 0; level < Land::levels; ++level) {
        const int64_t side = 1024 >> level;
        for (int k = 0; k < 6; ++k) {
            const Land::Tile tile{0, level, (side / 2 + k * 7919) % side, (side / 2 + k * 6101) % side};
            tiles.push_back(tile);
            const auto a = land.ground(tile), east = land.ground({0, level, tile.x + 1, tile.z}), south = land.ground({0, level, tile.x, tile.z + 1});
            bool fits = true;
            for (int i = 0; i <= n; ++i) {
                const int e = i * (n + 1) + n, w = i * (n + 1), s = n * (n + 1) + i;
                fits &= a.height[e] == east.height[w] && a.normal[e] == east.normal[w];
                fits &= a.height[s] == south.height[i] && a.normal[s] == south.normal[i];
            }
            check(fits, "neighbors share their edge");
            const double c = tile.cell();
            check(a.height[5 * (n + 1) + 9] == float(land.height(tile.west() + 9 * c, tile.north() + 5 * c, c)), "a tile holds the height of the place");
        }
    }

    // Threads take the tiles in turn, all from one Land.
    std::vector<Made> one, many(tiles.size());
    for (const auto& t : tiles) one.push_back(make(land, t));
    std::vector<std::thread> pool;
    for (size_t k = 0; k < 8; ++k)
        pool.emplace_back([&, k] {
            for (size_t i = k; i < tiles.size(); i += 8) many[i] = make(land, tiles[i]);
        });
    for (auto& t : pool) t.join();
    bool again = true, threads = true;
    for (size_t i = 0; i < tiles.size(); ++i) again &= make(land, tiles[i]) == one[i], threads &= many[i] == one[i];
    check(again, "a tile is the same twice");
    check(threads, "threads make the same tiles");

    // Plants stand on their tile, and Gaussians on the same trees.
    double woods = 0, trees = 0, under = 0;
    for (int k = 0; k < 64; ++k) {
        const Land::Tile four{0, 2, 40 + 23 * (k % 8), 30 + 27 * (k / 8)};
        const auto far = land.forest(land.ground(four));
        std::set<std::pair<float, float>> places, whole;
        for (const auto& g : far) places.insert({g.at[0], g.at[2]});
        for (int i = 0; i < 16; ++i) {
            const auto ground = land.ground(four.child(i / 4).child(i % 4), true);
            const auto& t = ground.tile;
            for (auto c : ground.cover) woods += c == Land::Soil ? t.cell() * t.cell() : 0;
            const auto plants = land.plants(ground);
            check(std::count_if(plants.begin(), plants.end(), [](const auto& p) { return p.model < 27; }) <= Land::mostTrees, "a tile holds no more trees than it says");
            for (const auto& p : plants) {
                check(p.x >= t.west() && p.x <= t.west() + t.size() && p.z >= t.north() && p.z <= t.north() + t.size(), "plants stay on their tile");
                check(std::abs(p.y + .1 - ground.at(p.x, p.z)) < .05, "plants stand on the ground");
                // Grass on open land does not count for the forest.
                const auto cell = [&](double v) { return std::min(int(v / t.cell()), Land::cells - 1); };
                const bool inside = ground.cover[size_t(cell(p.z - t.north())) * Land::cells + cell(p.x - t.west())] == Land::Soil;
                if (p.model < 27) trees += 1;
                else if (inside) under += 1;
                if (Land::models()[p.model].leaves > 0) whole.insert({p.x, p.z});
            }
        }
        check(places == whole, "distant trees stand where whole trees do");
    }
    printf("%.4f trees and %.4f small plants per square meter of forest\n", trees / woods, under / woods);
    check(std::abs(trees / woods - .029) < .003 && std::abs(under / woods - .07) < .005, "forest is as dense as it should be");

    // Stands have the leaves and colors of the trees they stand for.
    double worst[2]{};
    for (int k = 0; k < 64; ++k) {
        const Land::Tile tile{0, 3, 8 + 15 * (k % 8), 8 + 15 * (k / 8)};
        const auto sum = [](const std::vector<Land::Gaussian>& list, std::array<double, 4>& s) {
            for (const auto& g : list) {
                s[3] += g.area;
                for (int i = 0; i < 3; ++i) s[i] += g.area * Land::forestColors[int(g.kind) - 1][i];
            }
        };
        std::array<double, 4> stands{}, single{};
        sum(land.forest(land.ground(tile)), stands);
        for (int i = 0; i < 4; ++i) sum(land.forest(land.ground(tile.child(i))), single);
        if (single[3] < .2 * tile.size() * tile.size()) continue; // hardly any forest
        worst[0] = std::max(worst[0], std::abs(stands[3] / single[3] - 1));
        for (int i = 0; i < 3; ++i) worst[1] = std::max(worst[1], std::abs(stands[i] / stands[3] / (single[i] / single[3]) - 1));
    }
    printf("Stands against trees, worst of 64 tiles: leaf area %.1f%%, color %.1f%%\n", 100 * worst[0], 100 * worst[1]);
    check(worst[0] < .1 && worst[1] < .1, "stands match their trees");

    // Not checked, since other programs may keep the processor busy.
    double time[3]{};
    const auto clock = [&](double& t, auto&& work) {
        const auto start = std::chrono::steady_clock::now();
        auto out = work();
        t = std::max(t, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        return out;
    };
    for (const auto& t : tiles) {
        const auto ground = clock(time[0], [&] { return land.ground(t); });
        if (t.level == 0) clock(time[1], [&] { return land.plants(ground); });
        clock(time[2], [&] { return land.forest(ground); });
    }
    printf("Slowest tile: ground %.1f ms, plants %.1f ms, distant forest %.1f ms\n", time[0], time[1], time[2]);
    printf(failures ? "%d checks failed\n" : "Land: all checks passed\n", failures);
    return failures != 0;
}

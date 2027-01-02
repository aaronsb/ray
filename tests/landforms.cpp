// Sources of the large shape of a planet: plates with continents and floors of
// oceans, a map from a file, and one that nobody has heard of.
#include "land/globe.h"
#include "land/world_map.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <thread>
#include <tuple>
#include <unistd.h>

using namespace parametric;
using Vec = Planet::Vec;
using Tile = Planet::Tile;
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
static Vec spread(int k, int count) {
    const double y = 1 - (2 * k + 1.) / count, r = std::sqrt(1 - y * y), a = k * M_PI * (3 - std::sqrt(5.));
    return {r * std::cos(a), y, r * std::sin(a)};
}
static double size(const Vec& a) { return std::hypot(a[0], a[1], a[2]); }
// A place some meters away, along a bearing.
static Vec beside(const Vec& up, double far, double turn) {
    const double lat = globe::latitude(up);
    return globe::direction(lat + far * std::cos(turn) / Planet::radius, globe::longitude(up) + far * std::sin(turn) / Planet::radius / std::cos(lat));
}

int main() {
    check(Planet(1).home() == Planet::start, "the planet of the scenes keeps its start");

    for (int seed = 1; seed <= 3; ++seed) {
        const double share = seed == 2 ? .6 : .71;
        const Planet planet(seed, share, platesFor(seed, share));
        const double level = planet.seaLevel();
        constexpr int count = 6000;
        std::vector<double> y(count);
        parallel(count, [&](int k) { y[k] = planet.height(spread(k, count), 1024) - level; });
        std::sort(y.begin(), y.end());
        const auto below = [&](double h) { return double(std::lower_bound(y.begin(), y.end(), h) - y.begin()) / count; };
        const double floor = y[size_t(share * count / 2)], land = y[size_t((1 + share) * count / 2)];
        printf("Seed %d: sea at %.0f m, %.1f %% under water. Half of the floor lies below %.0f m, half of the land above %.0f m. %.1f %% lie between -2,000 and -300 m, %.1f %% are shelf, from %.0f to %.0f m\n",
               seed, level, 100 * below(0), floor, land, 100 * (below(-300) - below(-2000)), 100 * (below(0) - below(-200)), y.front(), y.back());
        check(std::abs(level) < 60, "coasts lie where the source put them");
        check(std::abs(below(0) - share) < .015, "the share of the sea is right");
        check(floor > -5200 && floor < -3700 && land > 150 && land < 900, "continents stand 4 to 5 km above the floor of the oceans");
        check(below(-300) - below(-2000) < .08, "with little between the two");
        check(below(0) - below(-200) > .01, "and shelves at their edges");
        check(y.front() < -6500 && y.back() > 2500, "there are trenches and high mountains");
        printf("  %.1f %% of the land lie above 2,000 m\n", 100 * (1 - below(2000)) / (1 - share));
        check(1 - below(2000) > .025 * (1 - share), "and whole chains of them");
        // Continents, and not crumbs: most places are like those 100 km away.
        std::atomic<int> same{0};
        parallel(1500, [&](int k) { same += planet.water(spread(k, 1500), 1024, false).wet() == planet.water(beside(spread(k, 1500), 100000, k), 1024, false).wet(); });
        check(same > 1290, "land and sea lie in large pieces");

        // Mountains young and old, as the source tells of them without noise.
        std::vector<Vec> places;
        for (int k = 0; k < 20000; ++k) places.push_back(spread(k, 20000));
        const auto none = [&](int, double, double, double) { return std::vector<double>(places.size()); };
        int young = 0, old = 0, all = 0;
        for (const auto& l : platesFor(seed, share)->at(places, 4096, none))
            if (l.height > 0) ++all, (l.worn > .5 ? old : young) += l.mountains > .25;
        printf("  %.1f %% of the land are young mountains, %.1f %% old ones\n", 100. * young / all, 100. * old / all);
        check(young > .02 * all && young < .25 * all, "young mountains stand at borders of plates");
        check(old > .03 * all && old < .35 * all, "and old ones where pieces of a continent met");

        // Where plates meet, one goes down: beside a trench, arcs or mountains
        // stand on one side, and the floor of the ocean lies on the other.
        const auto forms = platesFor(seed, share);
        const auto heightsAt = [&](const std::vector<Vec>& at) {
            std::vector<double> out;
            for (const auto& l : forms->at(at, 4096, [&](int, double, double, double) { return std::vector<double>(at.size()); })) out.push_back(l.height);
            return out;
        };
        int trenches = 0, right = 0;
        const auto all_ = heightsAt(places);
        for (size_t k = 0; k < places.size(); ++k) {
            if (all_[k] > -7500 || std::abs(places[k][1]) > .95) continue;
            std::vector<Vec> ring;
            for (int i = 0; i < 16; ++i) ring.push_back(beside(places[k], 260000, i * M_PI / 8));
            const auto y = heightsAt(ring);
            const size_t top = size_t(std::max_element(y.begin(), y.end()) - y.begin());
            ++trenches, right += y[top] > -2500 && y[(top + 8) % 16] < -3500;
        }
        printf("  %d of %d places in trenches have a high side and a deep one\n", right, trenches);
        check(trenches > 20 && right > .7 * trenches, "one plate goes down and the other stays up");

        // The start.
        const Vec home = planet.home();
        const double here = size(home) - Planet::radius;
        double sides = -1e9, top = -1e9, low = 1e9;
        for (int k = 0; k < 16; ++k) {
            const auto at = [&](double far, int turn) { return planet.height(beside(home, far, turn * M_PI / 16), 32) - here; };
            sides = std::max(sides, std::min(std::max(at(1000, k), at(1500, k)), std::max(at(1000, k + 16), at(1500, k + 16))));
            for (const double far : {1000., 2000., 3000., 4000., 5000., 7000.}) for (const int t : {k, k + 16}) top = std::max(top, at(far, t)), low = std::min(low, at(far, t) + here - level);
        }
        printf("  It starts %.0f m above the sea, between sides %.0f m high, with a ridge of %.0f m\n", here - level, sides, top);
        check(here - level > 10 && low > -5, "the start lies on dry land, and so does all around it");
        check(sides > 90 && top > 400, "in a valley with a ridge beside it");
        check(std::abs(here - planet.height(home, 2)) < .01 && home == planet.home(), "on the ground, and it is the same twice");
    }

    // Tiles agree along their edges, to the last bit.
    const Planet planet(1, .71, platesFor(1, .71));
    const Planet again(1, .71, platesFor(1, .71));
    constexpr int n = Planet::cells;
    std::atomic<int> across{0};
    parallel(17 * 24, [&](int k) {
        const int level = k % 17;
        Tile t = Planet::under(spread(k, 17 * 24), level);
        if (k % 3 == 0) t.x = 0; // beside the edge of a face
        const auto a = planet.ground(t);
        const auto twice = again.ground(t);
        check(a.height == twice.height && a.point == twice.point && a.cover == twice.cover && a.color == twice.color, "a tile is the same twice");
        for (int side = 0; side < 4; ++side) {
            const Tile next = t.neighbor(side);
            const auto b = planet.ground(next);
            const auto place = [&](const Planet::Ground& g, size_t i) { return Vec{g.origin[0] + g.point[i][0], g.origin[1] + g.point[i][1], g.origin[2] + g.point[i][2]}; };
            int back = 0;
            while (back < 4 && !(next.neighbor(back) == t)) ++back;
            const auto edge = [&](int s, int i) { return size_t(s == 0 ? i * (n + 1) : s == 1 ? i * (n + 1) + n : s == 2 ? i : n * (n + 1) + i); };
            bool forward = true, backward = true;
            for (int i = 0; i <= n; ++i) {
                forward &= place(a, edge(side, i)) == place(b, edge(back, i)) && a.height[edge(side, i)] == b.height[edge(back, i)];
                backward &= place(a, edge(side, i)) == place(b, edge(back, n - i)) && a.height[edge(side, i)] == b.height[edge(back, n - i)];
            }
            check(forward || backward, "tiles share their edges to the last bit");
            across += next.face != t.face;
        }
    });
    check(across > 50, "also from one face to the next");

    // The planet as a scene describes it.
    const auto described = [](int64_t seed, const char* landforms, std::map<std::string, double> values, double sea) {
        PlanetSpec spec;
        spec.seed = seed, spec.landforms = landforms, spec.values = std::move(values), spec.sea = sea;
        return spec;
    };
    const auto sameTiles = [&](const Planet& a, const Planet& b) {
        std::atomic<bool> same{true};
        parallel(68, [&](int k) {
            const auto t = Planet::under(spread(k, 68), k % 17);
            const auto p = a.ground(t), q = b.surface(t);
            if (p.height != q.height || p.point != q.point || p.normal != q.normal || p.cover != q.cover || p.color != q.color) same = false;
        });
        return bool(same);
    };
    const Planet plain = planetOf({});
    check(plain.home() == Planet::start && plain.seaLevel() == Planet::none, "a planet that names no landforms starts where it always did, without a sea");
    check(sameTiles(Planet(1), plain), "and has the same tiles to the last bit, also seen from above");
    check(sameTiles(Planet(7), planetOf(described(7, "noise", {}, 0))), "as has one that names those landforms");
    check(PlanetSpec{}.name() == "1" && described(3, "plates", {}, .71).name() == "3-plates" && described(3, "plates", {{"count", 12}}, .6).name() == "3-plates-count12-sea0.6", "addresses tell planets apart");
    // Qt sets the language of the system, and some write 0,6.
    if (std::setlocale(LC_ALL, "de_DE.utf8") || std::setlocale(LC_ALL, "fr_FR.utf8")) {
        check(described(3, "plates", {{"count", 12}}, .6).name() == "3-plates-count12-sea0.6", "in every language of the system");
        std::setlocale(LC_ALL, "C");
    }
    try { planetOf(described(1, "moon", {}, 0)), check(false, "landforms that nobody makes are refused"); } catch (const std::invalid_argument&) {}
    {
        const Planet drowned(1, 1, platesFor(1, 1));
        std::atomic<bool> all{true};
        parallel(20000, [&](int k) { if (drowned.height(spread(k, 20000), 32) > drowned.seaLevel()) all = false; });
        check(all, "a share of 1 covers all, with the summits");
        auto spec = described(5, "plates", {}, 1);
        spec.seaOf = "brine";
        const auto full = planetOf(spec);
        check(full.fullSea() && !full.frozenSea() && full.bodies().size() == 1 && full.bodies()[0].liquid == "brine",
              "a continuous sea retains its liquid");
        check(full.seaLevel() == 0 && full.home() == Vec{0,0,Planet::radius}, "a full sea starts at its surface on the prime meridian");
        spec.ice = Planet::Small{.7f,.8f,.9f};
        const auto ice = planetOf(spec);
        check(ice.fullSea() && ice.frozenSea() && ice.bodies().empty(), "a frozen ocean has no liquid surface");
        for (int i = 0; i < 6; ++i) {
            Vec up{};
            up[i / 2] = i % 2 ? -1 : 1;
            const auto water = full.water(up, 8);
            check(water.wet() && water.shore > 2e7 && water.depth == -full.height(up, 8), "no hidden shore in a point sample");
            for (int level : {0, 8, 16}) {
                const auto t = Planet::under(up, level);
                const auto liquid = full.surface(t), frozen = ice.surface(t), bed = ice.ground(t);
                check(liquid.low == 0 && liquid.high == 0 && liquid.point == frozen.point && bed.high < liquid.low, "no dry cells at any scale");
                check(frozen.color.size() == n * n && std::all_of(frozen.color.begin(), frozen.color.end(),
                      [&](const auto& c){return c == *spec.ice;}), "uniform ice covers the tile");
                check(ice.plants(frozen).empty() && full.forest(liquid).empty(), "a full sea has no vegetation");
            }
        }
        spec.bare = Planet::Small{.2f,.2f,.2f};
        for (int radius : {100000, 4444066, 20000000}) {
            spec.radiusM = radius;
            const auto shell = planetOf(spec);
            const Vec origin{0,0,double(radius)};
            const auto tile = Planet::under(origin, 0);
            const auto skin = shell.surface(tile), floor = shell.ground(tile);
            check(shell.home() == origin && shell.referenceRadius() == radius &&
                  shell.frozenSea() && shell.bodies().empty(), "ice datum without liquid");
            check(skin.low == 0 && skin.high == 0 && skin.color.front() == *spec.ice &&
                  skin.origin[2] + skin.point[0][2] == radius, "visible ice lies on the requested sphere");
            check(shell.surface(origin, 2) == 0 && floor.high == -Planet::assumedDepth &&
                  shell.water(origin, 2).depth == -shell.height(origin, 2), "estimated bed remains below ice");
        }
    }
    // From few plates to many, and from little water to much. 6,000 places tell
    // a share to about .6 points, and the level comes from others.
    for (const auto& [count, seed, share] : {std::tuple{3, 5, .71}, {16, 6, .71}, {3, 1, .71}, {0, 8, .1}, {0, 9, .95}}) {
        const Planet p = planetOf(described(seed, "plates", count ? std::map<std::string, double>{{"count", count}} : std::map<std::string, double>{}, share));
        std::atomic<int> wet{0};
        parallel(6000, [&](int k) { wet += p.water(spread(k, 6000), 32, false).wet(); });
        const Vec home = p.home();
        const double dry = size(home) - Planet::radius - p.seaLevel();
        printf("Seed %d with %d plates: %.1f %% under water for %.0f %%, start %.0f m above the sea\n", seed, count, wet / 60., 100 * share, dry);
        check(std::abs(wet / 6000. - share) < .015, "the share of the sea is right to 1.5 points");
        check(std::abs(p.seaLevel()) < 200, "coasts lie near height 0 with any number of plates and any sea");
        check(dry > 1.9 && dry < 900 && std::abs(dry + p.seaLevel() - p.height(home, 2)) < .01, "and the start is dry");
    }
    const double high = size(planetOf(described(2, "plates", {}, 0)).home()) - Planet::radius;
    check(high > 10 && high < 900, "plates without a sea have a start too");
    check(size(Planet(1, .8).home()) - Planet::radius > Planet(1, .8).seaLevel() + 1.9, "also where the usual start is under water");
    check(sameTiles(Planet(1, 0, platesFor(4, .71)), Planet(1, 0, platesFor(4, .71, 0))) && !sameTiles(Planet(1, 0, platesFor(4, .71, 5)), Planet(1, 0, platesFor(4, .71, 6))), "the number of plates counts");
    const Planet other = planetOf(described(1, "plates", {{"seed", 4}}, .71));
    check(std::abs(other.height(spread(3, 9), 65536) - Planet(4, .71, platesFor(4, .71)).height(spread(3, 9), 65536)) < 900 && sameTiles(planetOf(described(1, "plates", {{"seed", 1}}, 0)), Planet(1, 0, platesFor(1, 0))), "plates can have a seed of their own");

    // The sea as it shows: level, blue, and with the ground as it is elsewhere.
    std::atomic<int> covered{0}, open{0};
    parallel(340, [&](int k) {
        const auto t = Planet::under(spread(k, 340), k % 17);
        const auto bed = planet.ground(t), top = planet.surface(t);
        const float level = float(planet.seaLevel());
        for (int j = 0; j <= n; ++j)
            for (int i = 0; i <= n; ++i) {
                const size_t a = size_t(j) * (n + 1) + i;
                if (bed.height[a] > level) {
                    check(top.height[a] == bed.height[a] && top.point[a] == bed.point[a], "dry ground stays as it is");
                    ++open;
                    continue;
                }
                ++covered;
                const Vec at{top.origin[0] + top.point[a][0], top.origin[1] + top.point[a][1], top.origin[2] + top.point[a][2]};
                check(top.height[a] == level && std::abs(size(at) - Planet::radius - level) < .05 * (1 << std::max(0, k % 17 - 5)) + .01, "the sea is level");
                if (i < n && j < n && std::max({bed.height[a], bed.height[a + 1], bed.height[a + n + 1], bed.height[a + n + 2]}) < level - 40) {
                    const auto& c = top.color[size_t(j) * n + i];
                    check(c[2] > 2 * c[0] && c[2] > c[1], "and blue where it is deep");
                }
            }
    });
    check(covered > 100000 && open > 100000, "both were looked at");
    check(planet.surface(spread(0, 1), 32) >= planet.seaLevel(), "a place has the height of the sea at least");

    // Another source, made up here. The planet asks it and no other.
    struct Cone : Landforms {
        std::vector<Landform> at(const std::vector<Vec>& up, double, const Noise&) const override {
            std::vector<Landform> out;
            for (const auto& p : up) out.push_back({3000 - 6000 * std::acos(std::clamp(p[1], -1., 1.)), 0, 0, 0});
            return out;
        }
        std::optional<Vec> start() const override { return Vec{0, 3, 4}; }
    };
    PlanetSpec signedCoast;
    signedCoast.heights = std::make_shared<Cone>();
    signedCoast.sea = .3;
    signedCoast.radiusM = 4900000;
    signedCoast.bare.emplace();
    check(!signedCoast.scalableSurface(), "an absent weather field does not imply clear skies");
    signedCoast.clearHeightSource = true;
    check(signedCoast.scalableSurface(), "explicit clear sky supports a signed coast");
    signedCoast.weatherGrid = std::make_shared<WeatherGrid>();
    check(!signedCoast.scalableSurface(), "a single-layer grid cannot use the clear exemption");
    signedCoast.weatherGrid.reset();
    signedCoast.cloudField = std::make_shared<WeatherGrid>();
    check(!signedCoast.scalableSurface(), "a cloud field cannot use the clear exemption");

    const Planet cone(1, -1, std::make_shared<Cone>());
    check(std::abs(cone.height({0, 1, 0}, 64) - 3000) < 40 && std::abs(cone.height({1, 0, 0}, 64) - (3000 - 3000 * M_PI)) < 40, "the planet has the heights of its source");
    check(cone.seaLevel() == 0 && cone.water({0, 1, 0}, 64, false).depth < -2900, "whose sea stands at 0");
    const Vec named = cone.home();
    check(std::abs(named[1] / size(named) - .6) < 1e-9 && std::abs(size(named) - Planet::radius - cone.height(named, 2)) < .01, "and which names its start");

    // And a map from a file: an island of 2,000 m in a sea without depths.
    const std::string path = (std::filesystem::temp_directory_path() / ("ray-forms-" + std::to_string(getpid()) + ".map")).string();
    {
        std::ofstream out(path, std::ios::binary);
        out << "ray-map 1\nsize 360 180\nfrom -180 -90\nstep 1\nfields height sea\ndata\n";
        for (const bool sea : {false, true})
            for (int j = 0; j < 180; ++j)
                for (int i = 0; i < 360; ++i) {
                    const double far = std::hypot(i - 200, j - 100);
                    const float v = sea ? far > 20 : std::max(0., 2000 - 100 * far);
                    out.write(reinterpret_cast<const char*>(&v), sizeof v);
                }
    }
    const Planet island(1, -1, landformsFrom(std::make_shared<WorldMap>(path)));
    std::filesystem::remove(path);
    const auto at = [](double lat, double lon) { return globe::direction(lat * M_PI / 180, lon * M_PI / 180); };
    // Slopes are looked for in the same way at all latitudes, so no line runs
    // through the land where that changes.
    {
        std::ofstream out(path, std::ios::binary);
        out << "ray-map 1\nsize 720 360\nfrom -180 -90\nstep 0.5\nfields height\nnote terrain demo-5\ndata\n";
        for (int j = 0; j < 360; ++j)
            for (int i = 0; i < 720; ++i) {
                const float v = float(1500 + 900 * std::sin(i * .9) * std::cos(j * .7) + 500 * std::sin(i * .37 + j * .53));
                out.write(reinterpret_cast<const char*>(&v), sizeof v);
            }
    }
    PlanetSpec terrain;
    terrain.heightMap = PlanetSpec::HeightMap{path, "demo-5", .5};
    const Planet mapped = planetOf(terrain);
    const Vec datum{0, 0, Planet::radius};
    check(terrain.name() == "1-map-demo-5" && mapped.home() == datum, "stable map identity and frame");
    const auto sw = at(-89.75, -179.75);
    const auto raw = mapped.mapSample(sw);
    check(raw && raw->revision == "demo-5" && raw->scale == .5 && std::abs(raw->heightM - 1500) < .001,
          "the survey retains the provider height before scaling or detail");
    // The planet adds local detail. Check the metric input to that stage separately.
    const auto scaled = landformsFrom(std::make_shared<WorldMap>(path), .5);
    check(std::abs(scaled->at({sw}, 64, {}).front().height - 750) < .001, "terrain uses scaled elevations");
    const Planet reference(1, 0, scaled);
    check(mapped.height(sw, 64) == reference.height(sw, 64), "scene uses the scaled source plus local detail");
    // Equal angular samples retain the map and local terrain, with new metric placement.
    for (int radius : {100000, 4444066, 20000000}) {
        auto spec = terrain;
        spec.radiusM = radius;
        spec.bare = Planet::Small{.15f,.2f,.3f};
        const auto globe = planetOf(spec);
        check(spec.name() == "1-map-demo-5-r" + std::to_string(radius) && globe.referenceRadius() == radius &&
              globe.home() == Vec{0,0,double(radius)}, "radius-specific identity and origin");
        const auto a = Planet::under(datum, 0);
        const auto ground = globe.ground(a), neighbor = globe.ground(a.neighbor(1));
        for (int axis=0; axis<3; ++axis)
            check(ground.origin[axis] + ground.point[64][axis] == neighbor.origin[axis] + neighbor.point[0][axis],
                  "metric tile seam");
        check(std::abs(globe.height(datum,a.cell()*globe.metresPerNominal()) - ground.height[0]) < .002,
              "probe and mesh agree at equal angular resolution");
        check(std::abs(ground.origin[2] + ground.point[0][2] - radius - ground.height[0]) < .003,
              "elevations remain metres above the requested radius");
    }
    terrain.heightMap->id = "stale";
    bool refused = false;
    try { planetOf(terrain); } catch (const std::runtime_error&) { refused = true; }
    check(refused, "a stale revision cannot silently substitute another map");
    const Planet hills(1, 0, landformsFrom(std::make_shared<WorldMap>(path)));
    std::filesystem::remove(path);
    double worst = 0;
    for (int k = 0; k < 200; ++k)
        for (const double lat : {64.158067, -64.158067, 50., 88.}) worst = std::max(worst, std::abs(hills.height(at(lat - 1e-6, 1.8 * k), 2048) - hills.height(at(lat + 1e-6, 1.8 * k), 2048)));
    printf("Heights from a file change by %.2f m at most over 0.2 m\n", worst);
    check(worst < .3, "land from a file has no step at any latitude");
    check(std::abs(island.height(at(10.5, 30.5), 8192) - 1000) < 250 && std::abs(island.height(at(10.5, 20.5), 8192) - 1950) < 350, "a planet has the heights of a map");
    check(island.water(at(-40, 20), 64, false).depth > 200 && !island.water(at(10, 25), 64, false).wet(), "and its sea");

    double cost[2]{1e9, 1e9};
    const Planet today(1);
    for (int round = 0; round < 6; ++round)
        for (int i = 0; i < 2; ++i) {
            const auto from = std::chrono::steady_clock::now();
            for (int k = 0; k < 85; ++k) (i ? planet : today).ground(Planet::under(spread(k, 85), k % 17));
            cost[i] = std::min(cost[i], std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count() / 85);
        }
    printf("The ground of a tile takes %.2f ms, and %.2f with plates\n", cost[0], cost[1]);
    if (failures) return printf("%d failed\n", int(failures)), 1;
    printf("landforms ok\n");
}

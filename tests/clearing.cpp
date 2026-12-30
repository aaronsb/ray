// Plants keep out of the boxes of (clear ...), near and far, and nothing else
// changes.
#include "land/planet.h"
#include "scene/scene_loader.h"
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <set>

using parametric::Clearing;
using parametric::Land;
using parametric::Planet;
using parametric::SceneData;
using parametric::SceneLoader;
using Box = Clearing::Box;
using Vec = Planet::Vec;

#define CHECK(expr)                                                              \
    do {                                                                         \
        if (!(expr)) return fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #expr), 1; \
    } while (0)

namespace {
double dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec unit(const Vec& a) {
    const double n = std::sqrt(dot(a, a));
    return {a[0] / n, a[1] / n, a[2] / n};
}
Vec cross(const Vec& a, const Vec& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
template <class T> bool same(const T& a, const T& b) { return !std::memcmp(&a, &b, sizeof(T)); }
template <class T> bool same(const std::vector<T>& a, const std::vector<T>& b) { return a.size() == b.size() && (a.empty() || !std::memcmp(a.data(), b.data(), a.size() * sizeof(T))); }

// A scene on the planet, worked out here on its own, with its boxes.
struct Site {
    std::vector<Box> boxes;
    Vec up;
    Planet plain = Planet(1);
    Vec east = unit(cross({0, 1, 0}, up)), south = cross(east, up), origin{up[0] * Planet::radius, up[1] * Planet::radius, up[2] * Planet::radius};
    Planet cleared = plain.cleared(std::make_shared<Clearing>(boxes, origin, east, up, south));

    std::array<double, 2> placeOf(const Vec& world) const {
        const Vec d{world[0] - origin[0], world[1] - origin[1], world[2] - origin[2]};
        return {dot(east, d), dot(south, d)};
    }
    Vec worldOf(double x, double z) const {
        Vec p;
        for (int k = 0; k < 3; ++k) p[k] = origin[k] + x * east[k] + z * south[k];
        return p;
    }
    // How far a place is inside the boxes, or below 0 how far outside, about.
    double inside(double x, double z) const {
        double most = -1e30;
        for (const auto& b : boxes) most = std::max(most, std::min({x - b.x0, b.x1 - x, z - b.z0, b.z1 - z}));
        return most;
    }
    // All tiles of a level from one corner of a rectangle to the other.
    std::vector<Planet::Tile> tiles(int level, const Box& b) const {
        std::set<std::array<int64_t, 3>> seen;
        std::vector<Planet::Tile> out;
        for (double x = b.x0; x <= b.x1; x += 60)
            for (double z = b.z0; z <= b.z1; z += 60) {
                const auto t = Planet::under(worldOf(x, z), level);
                if (seen.insert({t.face, t.x, t.z}).second) out.push_back(t);
            }
        return out;
    }
};
Vec sum(const Vec& a, const std::array<float, 3>& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }

const std::vector<Box> boxes{{-300, -200, 40, 60}, {-900, 300, 700, 310}, {200, -700, 210, 900}, {100, 100, 101, 101}, {-50, -20, 90, 130}, {880, -1010, 1100, -800}};
const Box field{-1000, -1100, 1200, 1000}; // around them

std::string read(const std::string& text, SceneData& data) {
    std::string why;
    return SceneLoader::loadString(text, data, "", &why) ? "" : why;
}

int testLoader() {
    const auto folder = std::filesystem::temp_directory_path() / ("ray-clearing-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(folder);
    struct Gone { std::filesystem::path p; ~Gone() { std::filesystem::remove_all(p); } } gone{folder};
    std::ofstream(folder / "covers.mtl") << "newmtl soil\nKd .1 .1 .1\n";
    std::ofstream(folder / "covers.obj") << "mtllib covers.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl soil\nf 1 2 3\n";
    const std::string covers = "(obj-mesh covers \"" + (folder / "covers.obj").string() + "\") ";
    {
        SceneData data;
        const std::string base = covers + "(planet (seed 1)) ";
        const std::string placement = "(planet (placement-origin -12 170 300 45 2)) ";
        const auto why = read(base + placement + "(instance covers (at 3 4 5) (scale 3) file-materials) "
                              "(clear (box 0 1 2 3) (margin 1)) (sun (haze 0.000025)) "
                              "(lamp (at 1 2 3) (lumens 50) (rgb 1 1 1) (r 0.25) (beam 30) (aim 1 2 5))", data);
        if (!why.empty()) return fprintf(stderr, "%s\n", why.c_str()), 1;
        const auto& site = data.planetSpec.placementOrigin;
        CHECK(site && site->latitude == -12 && site->longitude == 170 && site->height == 300 && site->yaw == 45);
        CHECK(data.patchInstances.size() == 1 && data.patchInstances[0].x == 6 && data.patchInstances[0].scale == 6);
        CHECK(data.clearing.size() == 1 && same(data.clearing[0], Box{-2, 0, 6, 8}));
        CHECK(data.lights.lamps.size() == 1);
        const auto& lamp = data.lights.lamps[0];
        CHECK(lamp.at[1] == 4 && lamp.radius == .5f && lamp.lumens == 50 && lamp.aim[2] == 1);
        for (const char* wrong : {"91 0 0 0 1", "0 -181 0 0 1", "1 2", "0 0 0 0 0"}) {
            SceneData bad;
            CHECK(!read(base + "(planet (placement-origin " + wrong + "))", bad).empty());
        }
        SceneData twice, free;
        CHECK(!read(base + placement + placement, twice).empty());
        CHECK(!read(base + placement + "(planet (ground off))", free).empty());
    }
    for (const std::string world : {"(planet (seed 1)) ", "(land (seed 1)) "}) {
        SceneData data;
        CHECK(read(covers + world + "(clear (box -5 -6 7 8)) (let wide 2) (clear (margin $wide) (box 1.5 2 (+ 1 2) 4))", data).empty());
        CHECK(data.clearing.size() == 2 && same(data.clearing[0], Box{-5, -6, 7, 8}) && same(data.clearing[1], Box{-.5, 0, 5, 6}));
        SceneData none;
        CHECK(read(covers + world, none).empty() && none.clearing.empty());
    }
    for (const char* wrong : {"(clear)", "(clear (margin 1))", "(clear (box 1 2 3))", "(clear (box 1 2 3 4 5))", "(clear (box 3 2 1 4))", "(clear (box 1 4 3 4))", "(clear box 1 2 3 4)", "(clear 1 2 3 4)",
                              "(clear (box 1 2 3 4) (margin))", "(clear (box 1 2 3 4) (margin -1))", "(clear (box 1 2 3 4) (margin 1 2))", "(clear (box 1 2 3 4) (margin 1) (margin 1))",
                              "(clear (box 1 2 3 4) (box 1 2 3 4))", "(clear (box 1 2 3 4) (r 5))", "(clear (at 1 2) (r 5))"}) {
        SceneData data;
        const auto why = read(covers + "(planet (seed 1)) " + wrong, data);
        if (why.find("clear") == std::string::npos) return fprintf(stderr, "Not refused, or not clearly: %s: %s\n", wrong, why.c_str()), 1;
    }
    SceneData data;
    CHECK(read("(clear (box 1 2 3 4))", data) == "clear needs a land or a planet");
    CHECK(read("(planet (seed 1))\n(clear (box a 2 3 4))", data) == "Line 2: expected a number, not \"a\"");
    CHECK(read("(planet (seed 1)) (clear (box 3 2 1 4))", data).find("(clear (box x0 z0 x1 z1) (margin m))") != std::string::npos);
    return 0;
}

int testNear(const Planet& plain, const Site& site, const Box& field) {
    const auto& cleared = site.cleared;
    int gone[2]{}, kept[2]{}, close = 0;
    for (int level = 0; level <= 2; ++level) {
        const auto tiles = site.tiles(level, field);
        for (size_t k = 0; k < tiles.size(); k += level ? 1 : 3) {
            const auto ground = plain.ground(tiles[k], true), other = cleared.ground(tiles[k], true);
            CHECK(same(ground.height, other.height) && same(ground.point, other.point) && same(ground.normal, other.normal) && same(ground.cover, other.cover) && same(ground.color, other.color));
            const auto all = plain.plants(ground), left = cleared.plants(other);
            size_t at = 0;
            for (const auto& p : all) {
                const auto [x, z] = site.placeOf(sum(ground.origin, p.at));
                const double in = site.inside(x, z);
                const bool there = at < left.size() && same(left[at], p);
                if (std::abs(in) < .001) ++close; // rounding decides
                else CHECK(there == (in < 0));
                at += there, ++(there ? kept : gone)[p.model >= 27];
            }
            CHECK(at == left.size());
            if (level) CHECK(cleared.forest(other).size() <= 3 * left.size() && (left.empty() || !cleared.forest(other).empty()));
        }
    }
    printf("Near: %d trees and %d small plants gone, %d and %d as before, %d on an edge\n", gone[0], gone[1], kept[0], kept[1], close);
    CHECK(gone[0] > 1000 && gone[1] > 1000 && kept[0] > 1000 && kept[1] > 1000 && close < 20);
    return 0;
}

// The corners of the cube have the most skewed tiles. Many small boxes make sure
// that some lie where these reach furthest. One far away keeps all of them from
// sharing one set of bins, which would hide a reach that is too short.
int testCorner(const Planet& plain) {
    std::vector<Box> many{{40000, 40000, 40010, 40010}};
    for (double x = -700; x <= 700; x += 35)
        for (double z = -700; z <= 700; z += 35) many.push_back({x - 5, z - 5, x + 5, z + 5});
    return testNear(plain, {many, unit({1, -1, 1})}, {-600, -600, 600, 600});
}

// The spread of a stand to the sides, without its height.
double spread(const Land::Gaussian& g, const Vec& up) {
    const auto& s = g.shape;
    return s[0] + s[3] + s[5] - (up[0] * up[0] * s[0] + up[1] * up[1] * s[3] + up[2] * up[2] * s[5] + 2 * (up[0] * up[1] * s[1] + up[0] * up[2] * s[2] + up[1] * up[2] * s[4]));
}

int testFar(const Planet& plain, const Site& site) {
    const auto& cleared = site.cleared;
    constexpr int n = Planet::cells;
    int dropped = 0, parts = 0, whole = 0;
    double before = 0, after = 0, wanted = 0;
    for (int level = 3; level <= 7; ++level)
        for (const auto& t : site.tiles(level, field)) {
            const auto ground = plain.ground(t), other = cleared.ground(t);
            CHECK(same(ground.height, other.height) && same(ground.point, other.point) && same(ground.cover, other.cover));
            // What stands in each cell.
            const auto sorted = [&](const std::vector<Land::Gaussian>& list) {
                std::vector<std::vector<Land::Gaussian>> cells(n * n);
                for (const auto& g : list) {
                    const auto [x, z] = Planet::within(sum(ground.origin, {g.at[0], g.at[1], g.at[2]}), t);
                    cells[size_t(std::clamp(int(z / t.cell()), 0, n - 1)) * n + size_t(std::clamp(int(x / t.cell()), 0, n - 1))].push_back(g);
                }
                return cells;
            };
            const auto all = sorted(plain.forest(ground)), left = sorted(cleared.forest(other));
            for (int j = 0; j < n; ++j)
                for (int i = 0; i < n; ++i) {
                    const size_t k = size_t(j) * n + i;
                    const auto* q = &ground.point[size_t(j) * (n + 1) + i];
                    const std::array<double, 2> c[4] = {site.placeOf(sum(ground.origin, q[0])), site.placeOf(sum(ground.origin, q[1])), site.placeOf(sum(ground.origin, q[n + 1])), site.placeOf(sum(ground.origin, q[n + 2]))};
                    constexpr int tries = 40;
                    int in = 0, close = 0;
                    for (int a = 0; a < tries * tries; ++a) {
                        const double s = (a % tries + .5) / tries, r = (a / tries + .5) / tries;
                        double p[2];
                        for (int h = 0; h < 2; ++h) p[h] = (c[0][h] * (1 - s) + c[1][h] * s) * (1 - r) + (c[2][h] * (1 - s) + c[3][h] * s) * r;
                        const double deep = site.inside(p[0], p[1]);
                        in += deep > 0, close += std::abs(deep) < t.cell() / 10;
                    }
                    const double share = 1 - double(in) / (tries * tries);
                    if (!in && !close) { // nothing near changes nothing
                        CHECK(same(all[k], left[k]) && same(ground.color[k], other.color[k]));
                        whole += !all[k].empty();
                        continue;
                    }
                    if (all[k].empty()) { CHECK(left[k].empty() && same(ground.color[k], other.color[k])); continue; }
                    CHECK(all[k].size() == 1 && left[k].size() <= 4);
                    double area = 0;
                    for (const auto& g : left[k]) {
                        const Vec at = sum(ground.origin, {g.at[0], g.at[1], g.at[2]});
                        const auto [x, z] = site.placeOf(at);
                        CHECK(site.inside(x, z) < .05 && g.kind == all[k][0].kind && g.area > 0);
                        // A part stands in a quarter of the cell. Even leaves on both edges
                        // of that have no more than 3/4 of the spread of the whole.
                        CHECK(same(all[k], left[k]) || spread(g, unit(at)) < .8 * spread(all[k][0], unit(at)));
                        area += g.area;
                    }
                    if (std::abs(area / all[k][0].area - share) > .1) return fprintf(stderr, "Level %d: %.3f of the leaves are left on %.3f of a cell\n", level, area / all[k][0].area, share), 1;
                    before += all[k][0].area, after += area, wanted += share * all[k][0].area;
                    ++parts;
                    if (in == tries * tries && !close) { // nothing grows here, and the ground is the soil seen close by
                        CHECK(left[k].empty() && other.color[k] == Land::coverColors[Land::Soil]);
                        ++dropped;
                    }
                }
        }
    printf("Far: %d stands gone and %d as before. %d cells keep %.3f of their leaves, and %.3f of their ground is free\n", dropped, whole, parts, after / before, wanted / before);
    CHECK(dropped > 100 && whole > 1000 && parts > 1000 && std::abs(after - wanted) < .01 * before);
    return 0;
}

// The other side of the ball has the same x and z.
int testElsewhere(const Planet& plain, const Site& site) {
    const auto& cleared = site.cleared;
    for (int level : {0, 2, 4, 7})
        for (const Vec& p : {Vec{-Planet::start[0], -Planet::start[1], -Planet::start[2]}, Vec{Planet::radius, 0, 0}, site.worldOf(30000, 5000)}) {
            const auto t = Planet::under(p, level);
            const auto a = plain.ground(t, level <= 2), b = cleared.ground(t, level <= 2);
            CHECK(same(a.color, b.color) && same(plain.plants(a), cleared.plants(b)) && same(plain.forest(a), cleared.forest(b)));
        }
    return 0;
}

int testFlat(const Site& site) {
    const Land plain(1), cleared(1, std::make_shared<Clearing>(boxes));
    const auto inside = [&](double x, double z) { return site.inside(x, z); };
    int gone = 0, kept = 0, stands = 0, soil = 0, green = 0;
    for (int i = 0; i < 64; ++i) {
        const Land::Tile t{0, 0, 508 + i % 8, 508 + i / 8};
        const auto ground = plain.ground(t, true), other = cleared.ground(t, true);
        CHECK(same(ground.cover, other.cover));
        const auto all = plain.plants(ground), left = cleared.plants(other);
        size_t at = 0;
        for (const auto& p : all) {
            const double in = inside(p.x, p.z);
            const bool there = at < left.size() && same(left[at], p);
            CHECK(std::abs(in) < .01 || there == (in < 0));
            at += there, ++(there ? kept : gone);
        }
        CHECK(at == left.size());
    }
    for (int level = 1; level <= 5; ++level)
        for (int i = 0; i < 4; ++i) {
            const int64_t middle = int64_t(1) << (9 - level);
            const Land::Tile t{0, level, middle - i % 2, middle - i / 2};
            const auto ground = plain.ground(t, level <= 2), other = cleared.ground(t, level <= 2);
            const auto all = plain.forest(ground), left = cleared.forest(other);
            const float edge = level <= 2 ? .01f : .05f;
            double before = 0, after = 0;
            size_t same_ = 0;
            for (const auto& g : all) before += inside(g.at[0], g.at[2]) < 0 ? g.area : 0;
            for (const auto& g : left) after += g.area, same_ += std::any_of(all.begin(), all.end(), [&](const auto& a) { return same(a, g); });
            for (const auto& g : left) CHECK(inside(g.at[0], g.at[2]) < edge);
            CHECK(!all.empty() && left.size() > 100 && std::abs(after / before - 1) < .05 && (level > 2 ? same_ > 100 : same_ == left.size()));
            stands += int(left.size());
            // Seen from afar, ground under forest is green, and soil in a clearing.
            if (level <= 2) continue;
            constexpr int n = Land::cells;
            for (int j = 0; j < n; ++j)
                for (int i = 0; i < n; ++i) {
                    const double c = t.cell(), in = inside(t.west() + (i + .5) * c, t.north() + (j + .5) * c);
                    const auto before = ground.cover[size_t(j) * n + i], now = other.cover[size_t(j) * n + i];
                    const bool forest = before >= Land::Forest0 && before <= Land::Forest3;
                    if (forest && in > .75 * c) {
                        CHECK(now == Land::Soil);
                        ++soil;
                    } else if (!forest || in < -.75 * c) {
                        CHECK(now == before);
                        green += forest;
                    }
                }
        }
    printf("On flat land %d plants are gone and %d as before, and %d stands are left. %d cells are soil now, and %d green as before\n", gone, kept, stands, soil, green);
    CHECK(gone > 1000 && kept > 1000 && soil > 100 && green > 1000);
    return 0;
}

// Both ways to sort boxes give what comparing with each box gives.
int testBins() {
    const auto ask = [](const std::vector<Box>& list, double x, double z, double reach) {
        const auto around = Clearing(list).around(x, z, reach);
        for (int k = 0; k < 4000; ++k) {
            const double a = x + reach * (2 * std::fmod(k * .7548776662, 1.) - 1), b = z + reach * (2 * std::fmod(k * .5698402910, 1.) - 1);
            const bool in = std::any_of(list.begin(), list.end(), [&](const Box& q) { return a >= q.x0 && a <= q.x1 && b >= q.z0 && b <= q.z1; });
            if (in != (around && around->holds(a, b))) return false;
        }
        return true;
    };
    auto far = boxes;
    far.push_back({90000, 90000, 90010, 90010}), far.push_back({-70000, -400, 80000, -390}); // too far apart for one set of bins
    for (const auto& list : {boxes, far})
        for (const auto& [x, z, reach] : {std::array{0., 0., 300.}, {900., -900., 200.}, {0., 0., 1500.}, {90000., 90000., 40.}, {5000., -400., 60.}, {5000., 5000., 60.}, {0., 0., 100000.}})
            CHECK(ask(list, x, z, reach));
    CHECK(!Clearing(boxes).around(5000, 5000, 60) && !Clearing(far).around(5000, 5000, 60) && !Clearing({}).around(0, 0, 1e6));
    return 0;
}
} // namespace

int main() {
    const Planet plain(1);
    const Site start{boxes, unit(Planet::start)};
    // One with continents and a sea starts elsewhere, and its scene as well.
    parametric::PlanetSpec spec;
    spec.landforms = "plates", spec.sea = .71;
    const Planet other = parametric::planetOf(spec);
    const Site shore{boxes, unit(other.home()), other};
    CHECK(dot(shore.up, start.up) < .99);
    return testLoader() || testBins() || testNear(plain, start, field) || testNear(other, shore, field) || testCorner(plain) || testFar(plain, start) || testElsewhere(plain, start) || testElsewhere(other, shore) || testFlat(start);
}

// The finer map of clouds around the eye: how it is drawn, and that a place keeps
// its light when the map moves on with the eye.
#include "../src/apps/ray/cloud_map.h"
#include "../src/apps/ray/splat_levels.h"
#include <cstdio>
#include <random>

// What the shader has built in.
using std::abs;
static float clamp(float x, float a, float b) { return std::clamp(x, a, b); }
static float exp(float x) { return std::exp(x); }
static float exp2(float x) { return std::exp2(x); }
static float floor(float x) { return std::floor(x); }
static float max(float a, float b) { return std::max(a, b); }
static float min(float a, float b) { return std::min(a, b); }
#include "../shaders/includes/cloud_cell.glsl"
#include "../shaders/includes/blend_cells.glsl"

using namespace cloud_map;
constexpr int side = 256;
constexpr float size = 12;

// Heaps of Gaussians and some sheets, across the light and along it, in meters.
struct Blob { double u, v, along; float wide, far, depth; bool sheet; };
std::vector<Drop> on(const std::vector<Blob>& blobs, const Grid& grid) {
    std::vector<Drop> out;
    for (const auto& b : blobs) out.push_back({float((b.u - grid.u) / grid.cell - .5), float((b.v - grid.v) / grid.cell - .5), std::max(b.wide, .5f * grid.cell) / grid.cell, b.depth, float(b.along), b.far, b.sheet});
    return out;
}
struct Map {
    Grid grid;
    std::vector<std::array<float, 4>> cells;
};
Map made(const std::vector<Blob>& blobs, const Light& light, const Grid& grid) {
    std::vector<Cell> heaps(size_t(side) * side), sheets;
    // In two parts, as threads share the large map.
    std::vector<Cell> north(size_t(side) * 100), south(size_t(side) * (side - 100)), above[2];
    const auto drops = on(blobs, grid);
    draw(drops, side, 0, 100, north, above[0]), draw(drops, side, 100, side, south, above[1]);
    Map out{grid, {}};
    const Cell none;
    for (int j = 0; j < side; ++j)
        for (int i = 0; i < side; ++i) {
            const size_t k = size_t(j < 100 ? j : j - 100) * side + i;
            const auto& sheet = above[j >= 100];
            out.cells.push_back(packed((j < 100 ? north : south)[k], sheet.empty() ? none : sheet[k], light, grid, i, j));
        }
    return out;
}
const Map* asked = nullptr;
float slope = 1;
float cellLight(int i, int j, float place, float height) {
    const auto& c = asked->cells[size_t(j) * side + i];
    uint32_t sheet;
    std::memcpy(&sheet, &c[3], 4);
    return std::exp(-.7f * (heapCrossed(c[0], c[1], c[2], place) + sheetCrossed(sheet, height, slope)));
}
float lightAt(const Map& map, double u, double v, float place, float height) {
    asked = &map;
    return blendCells(float((u - map.grid.u) / map.grid.cell - .5), float((v - map.grid.v) / map.grid.cell - .5), place, height);
}

int main() {
    int bad = 0;
    const auto check = [&](bool ok, const char* what) { if (!ok) printf("FAILED: %s\n", what), ++bad; };
    check(resize(0, 50000) && resize(4e7f, 50000) && resize(50000, 4e7f),
          "opening, vertical descent and ascent refresh the cloud map");
    check(!resize(60000, 50000) && !resize(50000, 60000),
          "small height changes reuse the map");
    // A bank well outside the local map, with a low sun. The ray
    // behind it stays in shadow while the one in front gets sunlight.
    {
        const float reach = farReach(13000, 50000);
        const Light sun(QVector3D(1, .03f, 0).normalized());
        const Grid grid{-reach, -reach, 2 * reach / side};
        const auto distant = made({{120000, 0, 90000, 12000, 2000*2000, 4, false}}, sun, grid);
        check(reach > 450000 && lightAt(distant, 120000, 0, -30000, 0) < .2f, "a distant bank casts a long shadow");
        check(lightAt(distant, 120000, 0, 110000, 0) > .99f, "no shadow on the sunward side");
        check(farReach(2e7f, 4e7f) == 0, "no second map when the first covers the globe");
    }
    // A broad puff above the upper right edge. Leaning one way carries its
    // center past the old tile bound, though its soft edge is still visible.
    {
        SplatLevels built;
        built.levels.push_back({0, 1, 1});
        auto& puff = built.splats.emplace_back();
        puff.shape[0] = puff.shape[3] = puff.shape[5] = 80 * 80;
        LevelAsset asset;
        asset.radius = 100;
        asset.boundCloud(built, {});
        for (double roll : {-.24, 0., .24}) {
            const double above = (490 * std::cos(roll) + 360 * std::sin(roll) - 400) / std::hypot(1., .4);
            check(above < asset.cloudRadius, "rolling past the center keeps the visible part of a cloud");
        }
        check(asset.radius == 100, "soft edges do not change the level of detail");
    }
    std::mt19937 random(5);
    std::uniform_real_distribution<double> any;
    const Light light(QVector3D(.5f, .6f, -.3f).normalized());
    slope = sheetSlope(light.sun.y());
    // Far from the origin, as in a scene that has moved on.
    const double u0 = 14321.7, v0 = -9876.5;
    std::vector<Blob> blobs;
    for (int k = 0; k < 60; ++k) {
        const double u = u0 + 5000 * (any(random) - .5), v = v0 + 5000 * (any(random) - .5), along = 1000 + 3000 * any(random);
        for (int n = 0; n < 40; ++n) blobs.push_back({u + 300 * (any(random) - .5), v + 200 * (any(random) - .5), along + 200 * any(random), float(4 + 40 * any(random)), float(400 * any(random)), float(1.5 * any(random)), false});
    }
    for (int k = 0; k < 40; ++k) blobs.push_back({u0 + 5000 * (any(random) - .5), v0 + 5000 * (any(random) - .5), 9000 + 500 * any(random), float(200 + 300 * any(random)), 90000, .3f, true});

    // The product of a row and a column against an exponential for each cell.
    const Grid grid{cornerOn(u0, 77.7, size, side), cornerOn(v0, -33.3, size, side), size};
    std::vector<Cell> heaps(size_t(side) * side), sheets, plain[2]{std::vector<Cell>(heaps.size()), std::vector<Cell>(heaps.size())};
    const auto drops = on(blobs, grid);
    draw(drops, side, 0, side, heaps, sheets);
    for (const auto& d : drops) {
        const int far = int(2.5f * d.wide) + 1;
        for (int j = 0; j < side; ++j)
            for (int i = 0; i < side; ++i) {
                if (std::abs(i - std::lround(d.a)) > far || std::abs(j - std::lround(d.b)) > far) continue;
                const double t = d.peak * std::exp(-.5 * ((i - d.a) * (i - d.a) + (j - d.b) * (j - d.b)) / (d.wide * d.wide));
                auto& c = plain[d.sheet][size_t(j) * side + i];
                c.amount += float(t), c.place += t * d.place, c.square += t * (double(d.place) * d.place + d.far);
            }
    }
    double off = 0, most = 0;
    for (size_t k = 0; k < heaps.size(); ++k) {
        off = std::max({off, double(std::abs(heaps[k].amount - plain[0][k].amount)), double(std::abs(sheets[k].amount - plain[1][k].amount))}), most = std::max(most, double(heaps[k].amount));
        if (plain[0][k].amount > .01) off = std::max(off, 1e-3 * std::abs(heaps[k].place / heaps[k].amount - plain[0][k].place / plain[0][k].amount));
    }
    printf("Rows times columns: at most %.6f off, the deepest cell has %.1f\n", off, most);
    check(off < 1e-3 && most > 5, "a Gaussian is the product of a row and a column");

    // The eye has gone on by .15 of the reach. Where both maps lie, they agree.
    const auto jump = [&](const Grid& next, int* dark) {
        const Map now = made(blobs, light, grid), then = made(blobs, light, next);
        double out = 0;
        std::mt19937 again(9);
        for (int k = 0; k < 20000; ++k) {
            const double u = u0 + 1000 * (2 * any(again) - .8), v = v0 + 1000 * (2 * any(again) - 1.2);
            const float place = k % 2 ? 0.f : float(4000 * any(again)), height = float(place * light.sun.y());
            const float a = lightAt(now, u, v, place, height), b = lightAt(then, u, v, place, height);
            out = std::max(out, double(std::abs(a - b))), *dark += a < .5f;
        }
        return out;
    };
    const double gone = .15 * side * size / 2;
    int dark = 0;
    const Grid next{cornerOn(u0 + gone, 77.7, size, side), cornerOn(v0 - .7 * gone, -33.3, size, side), size};
    const double same = jump(next, &dark), other = jump({next.u + 5, next.v + 5, size}, &dark);
    printf("After a step of %.0f m the light at a place changes by at most %.5f, on cells that lie 5 m elsewhere by %.3f\n", gone, same, other);
    check(next.u != grid.u && next.v != grid.v, "the map has moved");
    check(dark > 2000, "the places lie in light and in shade");
    check(same < .002, "a place keeps its light when the map moves on");
    check(other > .02, "and would not on other cells");
    // The middle of the map is within half a cell of the eye.
    for (int k = 0; k < 1000; ++k) {
        const double eye = 40000 * (any(random) - .5), anchor = 40000 * (any(random) - .5), corner = cornerOn(eye, anchor, size, side);
        if (std::abs(corner + side / 2 * size - eye) > .51 * size || std::abs(std::remainder(corner - anchor, size)) > .02) { check(false, "the map lies around the eye, on cells that count from the anchor"); break; }
    }
    // From 1,000 to 3,500 m/s and back, while the load makes each map take 40 to 80 ms.
    int changes = 0, fine[2]{}, maps[2]{};
    double slowest = 1e9, fastest = 0, busy = 0;
    bool close = true;
    for (int k = 0; k < 2000; ++k) {
        const double speed = 1000 + 2500 * (1 - std::abs(k / 1000. - 1)), took = 40 + 40 * any(random), since = 900 / speed * 1000;
        const bool now = closeLook(close, since, took);
        if (now != close) ++changes, (now ? fastest : slowest) = speed;
        if (now) busy = std::max(busy, took / since);
        close = now, ++maps[speed > 2000], fine[speed > 2000] += now;
    }
    printf("Through the limit and back: %d changes of the level, to sketches at %.0f m/s and back at %.0f, a thread is busy for %.0f %% at most\n", changes, slowest, fastest, 100 * busy);
    check(changes == 2, "the level does not flip near the limit");
    check(close && fine[1] < maps[1] / 4 && busy < .15, "fast flight takes the sketches, and slow flight the finer level again");
    printf(bad ? "%d checks failed\n" : "Near map of clouds: all checks passed\n", bad);
    return bad != 0;
}

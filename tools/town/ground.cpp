// Prints the ground of the planet with seed 1 for a square of a scene, as the
// camera sees it nearby: heights on a grid, then the trees and small plants.
// generate.py builds and runs it to put houses on the ground.
//
// usage: ground west north east south step
#include "land/planet.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <tuple>

using parametric::Land;
using parametric::Planet;
using Vec = Planet::Vec;

static Vec unit(Vec a) {
    const double n = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    return {a[0] / n, a[1] / n, a[2] / n};
}
static Vec cross(const Vec& a, const Vec& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
static double dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

int main(int count, char** args) {
    if (count != 6) return fprintf(stderr, "usage: ground west north east south step\n"), 1;
    double in[5];
    for (int k = 0; k < 5; ++k) in[k] = std::atof(args[k + 1]);
    const auto [west, north, east, south, step] = in;
    if (!(east > west && south > north && step > 0)) return fprintf(stderr, "The square is empty\n"), 1;

    // The axes of the scene at its start, as LandFrame::above() makes them.
    const Vec up = unit(Planet::start), right = unit(cross({0, 1, 0}, up)), back = cross(right, up);
    const Vec axes[3] = {right, up, back};
    const auto toWorld = [&](double x, double y, double z) {
        Vec p;
        for (int k = 0; k < 3; ++k) p[k] = up[k] * (Planet::radius + y) + right[k] * x + back[k] * z;
        return p;
    };
    const auto toScene = [&](const Vec& p) {
        Vec d, q;
        for (int k = 0; k < 3; ++k) d[k] = p[k] - up[k] * Planet::radius;
        for (int k = 0; k < 3; ++k) q[k] = dot(axes[k], d);
        return q;
    };

    const Planet planet(1);
    std::map<std::tuple<int, int64_t, int64_t>, Planet::Ground> tiles;
    const auto tileAt = [&](const Vec& p) -> const Planet::Ground& {
        const auto tile = Planet::under(p, 0);
        const std::tuple key{tile.face, tile.x, tile.z};
        auto found = tiles.find(key);
        if (found == tiles.end()) found = tiles.emplace(key, planet.ground(tile)).first;
        return found->second;
    };
    const int across = int((east - west) / step) + 1, down = int((south - north) / step) + 1;
    printf("ground %d %d\n", across, down);
    for (int j = 0; j < down; ++j) {
        for (int i = 0; i < across; ++i) {
            const double x = west + i * step, z = north + j * step;
            const double bend = (x * x + z * z) / (2 * Planet::radius);
            const Vec p = toWorld(x, -bend, z);
            const auto& ground = tileAt(p);
            const auto at = Planet::within(p, ground.tile);
            printf("%.2f ", ground.heightAt(at[0], at[1]) - bend);
        }
        printf("\n");
    }
    for (const auto& [key, ground] : tiles)
        for (const auto& plant : planet.plants(ground)) {
            Vec p;
            for (int k = 0; k < 3; ++k) p[k] = ground.origin[k] + plant.at[k];
            const Vec q = toScene(p);
            if (q[0] < west || q[0] > east || q[2] < north || q[2] > south) continue;
            const auto& model = (planet.scatter() ? planet.scatter()->palette() : Land::models())[plant.model];
            printf("%s%d %.2f %.2f %.2f %.2f\n", model.name.c_str(), model.variant, q[0], q[1], q[2], plant.scale);
        }
}

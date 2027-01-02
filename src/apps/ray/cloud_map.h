#pragma once
// A map of clouds as the sun sees them: how much cloud each ray of light
// crosses, and the mean and spread of its place along the light. Nothing here
// needs a renderer.
#include "land_frame.h"
#include <cstring>
#include <vector>

namespace cloud_map {
// The sides of a map across the light, as in field/clouds.glsl.
struct Light {
    QVector3D sun, u, v;
    double radius;
    explicit Light(const QVector3D& to, double datum = parametric::Planet::radius) : sun(to), u(QVector3D::crossProduct({1e-4f, 1, 0}, to).normalized()), v(QVector3D::crossProduct(to, u)), radius(datum) {}
};
// Its corner on these sides, and the size of a cell. No size, no map.
struct Grid { float u = 0, v = 0, cell = 0; };

// A purely vertical flight can change the required cloud resolution
// without crossing any ground pages. Keep the hysteresis in one place.
inline bool resize(float reach, float wanted) {
    return wanted > 1.4f * reach || wanted < .6f * reach;
}

// Cover the horizon with room for the edge fade. From orbit the
// local map itself covers the globe, so no extra pass is needed.
inline float farReach(float height, float local, double r = parametric::Planet::radius) {
    const double h = std::max(3000.f, height);
    const float reach = float(1.5 * r * std::sqrt(h * (2 * r + h)) / (r + h));
    return reach > local ? reach : 0.f;
}

// The corner of a map around a middle, on cells that are counted from an anchor.
// Two such maps with cells of one size have the same cells where they overlap,
// and so the same light.
inline float cornerOn(double middle, double anchor, double cell, int side) { return float(anchor + std::floor((middle - anchor) / cell - side / 2 + .5) * cell); }

// Whether the next map may take the finer level of the clouds. In fast flight one
// is due soon after the last, and a thread would draw them most of the time. So
// one may take an eighth of the time between two. Once that was too much, it has
// to be a sixteenth, since times swing with the load, and the level would change
// with every map.
inline bool closeLook(bool before, double since, double took) { return since > (before ? 8 : 16) * took; }

// A Gaussian on the map: its middle and spread in cells, how deep it is there,
// its place along the light and the square of its spread along it.
struct Drop { float a, b, wide, peak, place, far; bool sheet; };
struct Cell { float amount = 0; double place = 0, square = 0; };

// Adds them to some rows of a map. A round Gaussian is one along the rows times
// one along the columns, so each needs an exponential for each of them and none
// for each cell.
inline void draw(const std::vector<Drop>& drops, int side, int first, int last, std::vector<Cell>& heaps, std::vector<Cell>& sheets) {
    std::vector<float> along(side);
    for (const auto& d : drops) {
        const int far = int(2.5f * d.wide) + 1, a = int(std::lround(d.a)), b = int(std::lround(d.b));
        const int west = std::max(0, a - far), east = std::min(side - 1, a + far), north = std::max(first, b - far), south = std::min(last - 1, b + far);
        if (west > east || north > south) continue;
        if (d.sheet && sheets.empty()) sheets.resize(heaps.size());
        const float sharp = .5f / (d.wide * d.wide);
        const double square = double(d.place) * d.place + d.far;
        for (int i = west; i <= east; ++i) along[i] = std::exp(-sharp * (i - d.a) * (i - d.a));
        for (int j = north; j <= south; ++j) {
            const float peak = d.peak * std::exp(-sharp * (j - d.b) * (j - d.b));
            Cell* row = &(d.sheet ? sheets : heaps)[size_t(j - first) * side];
            for (int i = west; i <= east; ++i) {
                const float t = peak * along[i];
                row[i].amount += t, row[i].place += double(t) * d.place, row[i].square += t * square;
            }
        }
    }
}

// What the shaders read of a cell, see cloud_cell.glsl: the depth of the heaps,
// their mean place and spread along the light, and the sheets in one number.
inline std::array<float, 4> packed(const Cell& heap, const Cell& sheet, const Light& light, const Grid& grid, int i, int j) {
    std::array<float, 4> out{};
    if (heap.amount > 1e-4f) {
        const double mean = heap.place / heap.amount;
        out = {heap.amount, float(mean), std::sqrt(std::max(25.f, float(heap.square / heap.amount - mean * mean))), 0};
    }
    if (sheet.amount > 1e-2f) {
        const double r = light.radius;
        const double place = sheet.place / sheet.amount, a = grid.u + (i + .5) * grid.cell, b = grid.v + (j + .5) * grid.cell;
        double at[3];
        for (int k = 0; k < 3; ++k) at[k] = a * light.u[k] + b * light.v[k] + place * light.sun[k];
        const double height = std::sqrt(at[0] * at[0] + (at[1] + r) * (at[1] + r) + at[2] * at[2]) - r;
        const uint32_t bits = land_math::packSheet(sheet.amount, height, std::sqrt(std::max(400., sheet.square / sheet.amount - place * place)));
        std::memcpy(&out[3], &bits, 4);
    }
    return out;
}
} // namespace cloud_map

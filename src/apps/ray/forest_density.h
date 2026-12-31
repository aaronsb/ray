#pragma once
// How dense a tile of forest is around each of its Gaussians, and how high they
// reach in it. Nothing here needs a renderer.
#include "splat_levels.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace forest_density {
// L1 spans four L0 tiles. Spend unused crown capacity on one finer
// sketch before the pixel picker chooses a level for the whole page.
constexpr uint32_t normalLimit = 16, closeLimit = 64;
constexpr bool fitsClose(size_t pieces, uint32_t treesPerTile) {
    return pieces <= 4ull * treesPerTile * normalLimit;
}

struct CrownSpacing {
    double area = 0, width = 0;
    void add(double modelArea, double lateralVariance, double scale) {
        const double weight = modelArea * scale * scale;
        area += weight;
        width += weight * scale * std::sqrt(lateralVariance);
    }
    // Mixed pages can have a large sigma from the ground sheets. Use
    // the estimated linear spacing of the extra crown pieces as an
    // upper bound on the first merge error. Preserve all later levels.
    void apply(std::vector<SplatLevels::Level>& levels) const {
        if (area <= 0 || levels.size() < 2) return;
        levels[1].sigma = std::min(levels[1].sigma, float(width / (std::sqrt(double(closeLimit)) * area)));
    }
};

// Pieces of trees in a tile face any way, so their normal says nothing. It holds
// what crownSky and crownSun in field/levels.glsl need instead: the area of
// leaves over a unit of ground in steps of 1/16, how high the piece lies above
// the mean of the leaves around it, in 1/128 of their spread and from -8 on, and
// that spread in 1/64 m. A spread of directions above 1 marks them.
//
// ground holds the points of the tile in rows, as many as in a column. Its area
// is shared out like that of the leaves, since the cells here are turned against
// the tile, and at its edges hold less ground than others.
inline void crowns(SplatLevels& splats, const std::vector<QVector3D>& ground, const QVector3D& up, bool stands, bool surveyed = false, float sampleWidth = 0) {
    // Surveyed stands already sum the leaf area of their plots. Compensate
    // for the display opacity fit when projecting them into either light map.
    // Legacy stands have a different area convention and keep their old fit.
    constexpr float standOpacity = .47f;
    splats.shadowAreaScale = stands && surveyed ? 1.f / standOpacity : 1.f;
    const QVector3D u = QVector3D::crossProduct(up, std::abs(up.x()) < .7f ? QVector3D(1, 0, 0) : QVector3D(0, 0, 1)).normalized(), v = QVector3D::crossProduct(u, up);
    const auto& finest = splats.levels[0];
    float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
    const auto on = [&](const SplatLevels::Splat& s, const QVector3D& a) { return a.x() * s.at[0] + a.y() * s.at[1] + a.z() * s.at[2]; };
    const auto wide = [](const SplatLevels::Splat& s, const QVector3D& a) {
        return a.x() * a.x() * s.shape[0] + a.y() * a.y() * s.shape[3] + a.z() * a.z() * s.shape[5] + 2 * (a.x() * a.y() * s.shape[1] + a.x() * a.z() * s.shape[2] + a.y() * a.z() * s.shape[4]);
    };
    for (uint32_t i = finest.first; i < finest.first + finest.count; ++i) {
        const float a = on(splats.splats[i], u), b = on(splats.splats[i], v);
        lo[0] = std::min(lo[0], a), hi[0] = std::max(hi[0], a), lo[1] = std::min(lo[1], b), hi[1] = std::max(hi[1], b);
    }
    for (const auto& p : ground) {
        const float a = QVector3D::dotProduct(p, u), b = QVector3D::dotProduct(p, v);
        lo[0] = std::min(lo[0], a), hi[0] = std::max(hi[0], a), lo[1] = std::min(lo[1], b), hi[1] = std::max(hi[1], b);
    }
    // Cells as wide as those of the map of leaves, or as the stands of a coarse tile.
    // A coverage sample describes a whole footprint. Counting all its
    // area at the centre of a much finer bin makes it appear opaque.
    const float cell = std::max({6.7f, sampleWidth, (hi[0] - lo[0]) / 62, (hi[1] - lo[1]) / 62});
    const int w = int((hi[0] - lo[0]) / cell) + 2, h = int((hi[1] - lo[1]) / cell) + 2;
    struct Cell { float ground = 0, area = 0, high = 0, square = 0; };
    std::vector<Cell> cells(size_t(w) * h);
    for (uint32_t i = finest.first; i < finest.first + finest.count; ++i) {
        const auto& s = splats.splats[i];
        const float a = (on(s, u) - lo[0]) / cell, b = (on(s, v) - lo[1]) / cell, y = on(s, up), tall = wide(s, up);
        for (int k = 0; k < 4; ++k) {
            const int x = int(a) + (k & 1), z = int(b) + (k >> 1);
            const float part = s.area * (k & 1 ? a - int(a) : 1 - a + int(a)) * (k >> 1 ? b - int(b) : 1 - b + int(b));
            auto& c = cells[size_t(z) * w + x];
            c.area += part, c.high += part * y, c.square += part * (y * y + tall);
        }
    }
    const size_t side = size_t(std::lround(std::sqrt(double(ground.size()))));
    for (size_t j = 0; j + 1 < side; ++j)
        for (size_t i = 0; i + 1 < side; ++i) {
            const auto *at = &ground[j * side + i], *next = at + side;
            const auto cross = QVector3D::crossProduct(at[1] - at[0], next[0] - at[0]) + QVector3D::crossProduct(next[0] - next[1], at[1] - next[1]);
            const float quarter = std::abs(QVector3D::dotProduct(cross, up)) / 8;
            for (int q = 0; q < 4; ++q) {
                const float x = q & 1 ? .75f : .25f, z = q >> 1 ? .75f : .25f;
                const auto p = (1 - z) * ((1 - x) * at[0] + x * at[1]) + z * ((1 - x) * next[0] + x * next[1]);
                const float a = (QVector3D::dotProduct(p, u) - lo[0]) / cell, b = (QVector3D::dotProduct(p, v) - lo[1]) / cell;
                for (int k = 0; k < 4; ++k)
                    cells[size_t(int(b) + (k >> 1)) * w + int(a) + (k & 1)].ground += quarter * (k & 1 ? a - int(a) : 1 - a + int(a)) * (k >> 1 ? b - int(b) : 1 - b + int(b));
            }
        }
    for (auto& s : splats.splats) {
        const float a = std::clamp((on(s, u) - lo[0]) / cell, 0.f, w - 1.001f), b = std::clamp((on(s, v) - lo[1]) / cell, 0.f, h - 1.001f);
        Cell sum;
        for (int k = 0; k < 4; ++k) {
            const int x = int(a) + (k & 1), z = int(b) + (k >> 1);
            const float part = (k & 1 ? a - int(a) : 1 - a + int(a)) * (k >> 1 ? b - int(b) : 1 - b + int(b));
            const auto& c = cells[size_t(z) * w + x];
            sum.ground += part * c.ground, sum.area += part * c.area, sum.high += part * c.high, sum.square += part * c.square;
        }
        const float mean = sum.high / std::max(1e-6f, sum.area), tall = std::clamp(std::sqrt(std::max(.01f, sum.square / std::max(1e-6f, sum.area) - mean * mean)), .5f, 31.f);
        float over = sum.area / std::max(.05f * cell * cell, sum.ground), lift = 0;
        if (stands) {
            // One Gaussian for a stand lies in the middle of the leaves, but of
            // trees one sees the tops, and in dense forest little else. It also
            // has no gaps, so it takes fewer leaves to cover as much ground.
            // Fitted to the trees that grow in eight places of the planet.
            over *= .956f, lift = .691f + .605f * std::log(std::max(.5f, over) / 10);
            s.area *= standOpacity;
        }
        s.normal = uint32_t(std::clamp(over * 16, 1.f, 1023.f)) | uint32_t(std::clamp((on(s, up) - mean) / tall + lift + 8, 0.f, 15.9f) * 128) << 10 | uint32_t(tall * 64) << 21;
        if (!s.lowCover()) s.spread = 2 + std::floor(std::max(0.f,-s.spread))/128.f; // retain terrain-following sheets
    }
}
}

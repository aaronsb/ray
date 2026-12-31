#pragma once

#include "scatter_shadow.h"
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

// The tail of binding 32, only for streamed landscapes viewed in metal.
// Each square holds a vertical Gaussian. Groups of squares also publish
// conservative height bounds so an oblique ray can skip empty space.
namespace reflected_cover {
constexpr int side = 1024, block = 32, across = side / block;
constexpr int layer = side * side + across * across;
constexpr std::size_t bytes = 2 * layer * 8;
using RGB = std::array<float, 3>;
struct Cell {
    float mass = 0, mean = 0, moment = 0;
    RGB color{};
    void add(float w, float y, float variance, RGB rgb) {
        if (w <= 0)
            return;
        mass += w;
        const float delta = y - mean;
        mean += w / mass * delta;
        moment += w * (variance + delta * (y - mean));
        for (int j = 0; j < 3; ++j)
            color[j] += w * rgb[j];
    }
};

struct Grid {
    std::vector<Cell> cells;
    float x, z, step;
    Grid(float cx, float cz, float step)
        : cells(side * side), x((std::floor(cx / step) - side / 2) * step), z((std::floor(cz / step) - side / 2) * step), step(step) {}

    void add(float px, float py, float pz, float area, float horizontal, float vertical, RGB color) {
        if (!(area > 0))
            return;
        const float u = (px - x) / step - .5f, v = (pz - z) / step - .5f;
        if (u < 0 || v < 0 || u >= side - 1 || v >= side - 1 || horizontal > step * step * 12)
            return;
        const int i = int(u), j = int(v);
        const float fx = u - i, fz = v - j;
        // A compact tent filter deposits half the surface area over four
        // cells. Large regional averages cannot locate individual stands.
        const float w = .5f * area / (step * step);
        auto *out = cells.data() + j * side + i;
        out[0].add(w * (1 - fx) * (1 - fz), py, vertical, color);
        out[1].add(w * fx * (1 - fz), py, vertical, color);
        out[side].add(w * (1 - fx) * fz, py, vertical, color);
        out[side + 1].add(w * fx * fz, py, vertical, color);
    }

    void pack(uint32_t *out) const {
        auto *bounds = out + 2 * side * side;
        for (int b = 0; b < across * across; ++b) {
            bounds[2 * b] = UINT32_MAX;
            bounds[2 * b + 1] = 0;
        }
        for (int i = 0; i < side * side; ++i) {
            const auto &c = cells[i];
            const auto opacity = uint32_t(std::round(255 * std::sqrt(std::min(1.f, c.mass / 16))));
            out[2 * i] = out[2 * i + 1] = 0;
            if (!opacity)
                continue;
            const float spread = std::max(.35f * step, std::sqrt(std::max(0.f, c.moment / c.mass)));
            out[2 * i] = scatter_shadow::pack(c.mean, spread, true);
            uint32_t tint = opacity << 24;
            for (int j = 0; j < 3; ++j)
                tint |= uint32_t(std::round(255 * std::sqrt(std::clamp(c.color[j] / c.mass, 0.f, 1.f)))) << (8 * j);
            out[2 * i + 1] = tint;
            const auto mid = int(out[2 * i] & 0xffffffu);
            const auto margin = int(std::ceil(128 * (3 * spread + step)));
            auto *range = bounds + 2 * ((i / side / block) * across + (i % side) / block);
            range[0] = std::min(range[0], uint32_t(std::max(0, mid - margin)));
            range[1] = std::max(range[1], uint32_t(mid + margin));
        }
    }
};
} // namespace reflected_cover

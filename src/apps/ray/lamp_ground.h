#pragma once
// The ground for the light of lamps: where a ray meets it, and what it gives
// back there. In the coordinates of the scene as it was at the start.
#include "../../parametric/land/planet.h"
#include "land_frame.h"
#include "lamp_tree.h"
#include <map>
#include <optional>

class LampGround {
  public:
    using Vec = lamp_tree::Vec;
    using Planet = parametric::Planet;
    using Land = parametric::Land;
    LampGround(const Land& land, const std::optional<Planet>& planet, const LandFrame& start) : land(land), planet(planet), start(start) {}

    // Meters above the ground. Tiles of level 1 have cells of 4 m.
    float above(const Vec& p, int level) { return at(p, level, nullptr); }
    lamp_tree::Hit cast(const Vec& from, const Vec& d) {
        lamp_tree::Hit hit;
        const float first = above(from, 1);
        // What starts below the ground, by rounding or coarse cells, starts on it.
        const Vec eye = first < .05f ? Vec{from[0], from[1] - first + .05f, from[2]} : from;
        float clear = std::max(.05f, first), t = 0, before = 0;
        while (t < 4000) {
            before = t;
            t += std::clamp(.5f * clear, .4f + .004f * t, 80.f);
            const Vec p = lamp_tree::along(eye, d, t);
            clear = above(p, t < 250 ? 1 : 3);
            if (clear > 2500 || (clear > 300 && d[1] > .8f)) return hit;
            if (clear > 0) continue;
            for (int k = 0; k < 8; ++k) {
                const float middle = (before + t) / 2;
                (above(lamp_tree::along(eye, d, middle), t < 250 ? 1 : 3) > 0 ? before : t) = middle;
            }
            hit.any = true, hit.far = t, hit.at = lamp_tree::along(eye, d, t);
            at(hit.at, t < 250 ? 1 : 3, &hit);
            return hit;
        }
        return hit;
    }

  private:
    const Land& land;
    const std::optional<Planet>& planet;
    LandFrame start;
    std::map<std::array<int64_t, 4>, Planet::Ground> round;
    std::map<std::array<int64_t, 4>, Land::Ground> flat;

    float at(const Vec& p, int level, lamp_tree::Hit* hit) {
        constexpr int cells = Land::cells, row = cells + 1;
        const auto cellOf = [&](double a, double size) { return std::clamp(int(a / size), 0, cells - 1); };
        if (planet) {
            const auto world = start.toWorld({p[0], p[1], p[2]});
            const auto t = Planet::under(world, level);
            auto it = round.find({t.face, level, t.x, t.z});
            if (it == round.end()) it = round.emplace(std::array<int64_t, 4>{t.face, level, t.x, t.z}, planet->surface(t)).first;
            const auto& g = it->second;
            const auto [x, z] = Planet::within(world, t);
            if (hit) {
                const int i = cellOf(x, t.cell()), j = cellOf(z, t.cell());
                const auto n = start.turned(land_math::Vec{g.normal[size_t(j) * row + i][0], g.normal[size_t(j) * row + i][1], g.normal[size_t(j) * row + i][2]});
                hit->up = lamp_tree::unit({n.x(), n.y(), n.z()});
                hit->back = g.color[size_t(j) * cells + i];
            }
            return float(std::sqrt(land_math::dot(world, world)) - planet->referenceRadius() - g.heightAt(std::clamp(x, 0., t.size()), std::clamp(z, 0., t.size())));
        }
        const Land::Tile sized{0, level, 0, 0};
        const auto index = [&](float a) { return int64_t(std::floor((a + Land::side / 2) / sized.size())); };
        const Land::Tile t{0, level, index(p[0]), index(p[2])};
        auto it = flat.find({0, level, t.x, t.z});
        if (it == flat.end()) it = flat.emplace(std::array<int64_t, 4>{0, level, t.x, t.z}, land.ground(t)).first;
        const auto& g = it->second;
        const double x = p[0] - t.west(), z = p[2] - t.north();
        if (hit) {
            const int i = cellOf(x, t.cell()), j = cellOf(z, t.cell());
            hit->up = lamp_tree::unit(g.normal[size_t(j) * row + i]);
            hit->back = Land::coverColors[g.cover[size_t(j) * cells + i]];
        }
        return float(p[1] - g.at(p[0], p[2]) + (double(p[0]) * p[0] + double(p[2]) * p[2]) / (2 * Planet::radius));
    }
};

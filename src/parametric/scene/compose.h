#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

// Things composed of Gaussians on two levels. A few large parts give the outline.
// Each part is the unit ball under a linear map, so it may be stretched, turned
// and sheared. One distance function over all parts joins them, and small pieces
// lie where it says that the surface of the whole is.
namespace parametric::compose {
using Vec = std::array<double, 3>;
using Map = std::array<Vec, 3>; // the columns: where x, y and z go

inline Vec times(const Map& m, const Vec& v) {
    Vec out;
    for (int k = 0; k < 3; ++k) out[k] = m[0][k] * v[0] + m[1][k] * v[1] + m[2][k] * v[2];
    return out;
}
inline Map chain(const Map& a, const Map& b) { return {times(a, b[0]), times(a, b[1]), times(a, b[2])}; }
inline double determinant(const Map& m) {
    return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[1][0] * (m[0][1] * m[2][2] - m[0][2] * m[2][1]) + m[2][0] * (m[0][1] * m[1][2] - m[0][2] * m[1][1]);
}
inline Map inverse(const Map& m) {
    const double d = 1 / determinant(m);
    Map out;
    for (int c = 0; c < 3; ++c)
        for (int r = 0; r < 3; ++r) {
            const int c1 = (c + 1) % 3, c2 = (c + 2) % 3, r1 = (r + 1) % 3, r2 = (r + 2) % 3;
            out[r][c] = (m[c1][r1] * m[c2][r2] - m[c1][r2] * m[c2][r1]) * d;
        }
    return out;
}
// Negative inside, in the units of the parts.
class Outline {
  public:
    explicit Outline(double soft) : soft(soft) {}
    void add(const Vec& at, const Map& ball) {
        Part part{at, inverse(ball), 0};
        // Along the thinnest way out, the inverse stretches most. Applied again
        // and again it turns nearly any way to that one.
        Vec way{.62, .54, .57};
        double most = 0;
        for (int k = 0; k < 40; ++k) {
            const Vec u = times(part.back, way);
            for (int i = 0; i < 3; ++i) way[i] = part.back[i][0] * u[0] + part.back[i][1] * u[1] + part.back[i][2] * u[2];
            most = std::sqrt(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
            for (double& v : way) v /= most;
        }
        part.thin = 1 / std::sqrt(most);
        parts.push_back(part);
    }
    // To one part alone. Exact at its surface and nearly right around it.
    double to(size_t part, const Vec& p) const {
        const Part& e = parts[part];
        const Vec u = times(e.back, {p[0] - e.at[0], p[1] - e.at[1], p[2] - e.at[2]});
        const double far = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
        if (far < 1e-9) return -e.thin; // the middle has no way out of its own
        Vec steep;
        for (int k = 0; k < 3; ++k) steep[k] = e.back[k][0] * u[0] + e.back[k][1] * u[1] + e.back[k][2] * u[2];
        return far * (far - 1) / (std::sqrt(steep[0] * steep[0] + steep[1] * steep[1] + steep[2] * steep[2]) + 1e-12);
    }
    struct Place { double joined, nearest; }; // a smooth union as in sdf/csg.glsl, and the least of all distances
    Place at(const Vec& p) const {
        Place out{1e30, 1e30};
        for (size_t k = 0; k < parts.size(); ++k) {
            const double d = to(k, p), h = std::clamp(.5 + .5 * (out.joined - d) / soft, 0., 1.);
            out.joined = (1 - h) * std::min(out.joined, 1e9) + h * d - soft * h * (1 - h);
            out.nearest = std::min(out.nearest, d);
        }
        return out;
    }

  private:
    struct Part { Vec at; Map back; double thin; }; // the least distance from the middle to the surface
    std::vector<Part> parts;
    double soft;
};

// Bubbles all over the joined surface of the parts, and smaller ones on them,
// and so on, like the head of a cauliflower. Each sits on a larger one, so none
// hangs free, and where parts overlap only the surface of the whole has any: what
// lies inside of another part is left out. from is the reach of the largest, as
// a share of the thinnest way through a part.
struct Bubble { Vec at; double reach; size_t part; int level; };
// Bubbles of one size, by place.
class Grid {
  public:
    Grid(const std::vector<Bubble>& all, size_t first, size_t last) {
        for (size_t k = first; k < last; ++k) cell = std::max(cell, all[k].reach);
        for (size_t k = first; k < last; ++k) places[key(at(all[k].at, 0), at(all[k].at, 1), at(all[k].at, 2))].push_back(uint32_t(k));
    }
    // Whether a place lies deep inside one of them, but for one.
    bool hides(const std::vector<Bubble>& all, const Vec& p, size_t but) const {
        for (int64_t x = at(p, 0) - 1; x <= at(p, 0) + 1; ++x)
            for (int64_t y = at(p, 1) - 1; y <= at(p, 1) + 1; ++y)
                for (int64_t z = at(p, 2) - 1; z <= at(p, 2) + 1; ++z) {
                    const auto found = places.find(key(x, y, z));
                    if (found == places.end()) continue;
                    for (uint32_t k : found->second) {
                        const Bubble& o = all[k];
                        const double a = p[0] - o.at[0], b = p[1] - o.at[1], c = p[2] - o.at[2];
                        if (k != but && a * a + b * b + c * c < .55 * o.reach * o.reach) return true;
                    }
                }
        return false;
    }

  private:
    int64_t at(const Vec& p, int k) const { return int64_t(std::floor(p[size_t(k)] / cell)); }
    static uint64_t key(int64_t x, int64_t y, int64_t z) { return uint64_t(x + (1 << 20)) << 42 | uint64_t(y + (1 << 20)) << 21 | uint64_t(z + (1 << 20)); }
    double cell = 1e-9;
    std::unordered_map<uint64_t, std::vector<uint32_t>> places;
};
template <class Random>
std::vector<Bubble> cover(const Outline& outline, const std::vector<Vec>& middles, const std::vector<Map>& balls, double from, double most, int levels, Random& random) {
    std::vector<Bubble> out;
    const auto length = [](const Vec& v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); };
    for (size_t part = 0; part < balls.size(); ++part) {
        const Map& ball = balls[part];
        const double a = length(ball[0]), b = length(ball[1]), c = length(ball[2]), size = std::min(most, from * std::min({a, b, c}));
        const double steep = std::max({a * b, a * c, b * c});
        // Even over the ball is not even over the part, so more are tried and
        // those kept that make it so.
        const Map back = inverse(ball);
        const double whole = std::abs(determinant(ball));
        const int tries = int(2.6 * 4 * M_PI * steep / (M_PI * size * size));
        for (int k = 0; k < tries; ++k) {
            const double y = 1 - (2 * k + 1.) / tries, r = std::sqrt(1 - y * y), turn = k * M_PI * (3 - std::sqrt(5.)) + .6 * random.uniform();
            const Vec u{r * std::cos(turn), y, r * std::sin(turn)};
            Vec up; // the way out, and how much the surface is stretched there
            for (int i = 0; i < 3; ++i) up[i] = back[i][0] * u[0] + back[i][1] * u[1] + back[i][2] * u[2];
            const double much = length(up), reach = size * (.62 + .6 * random.uniform()), chance = random.uniform();
            if (chance * steep > much * whole) continue;
            Vec at = times(ball, u);
            for (int i = 0; i < 3; ++i) at[i] += middles[part][i] - up[i] / much * .45 * reach;
            if (outline.to(part, at) - outline.at(at).nearest > .25 * reach) continue;
            out.push_back({at, reach, part, 0});
        }
    }
    // Those deep inside another would not show. A grid for each level finds it.
    std::vector<Grid> grids;
    size_t first = 0;
    for (int level = 1; level < levels; ++level) {
        const size_t last = out.size();
        grids.emplace_back(out, first, last);
        for (size_t p = first; p < last; ++p) {
            const Bubble parent = out[p];
            const int tries = level == 1 ? 15 : level == 2 ? 12 : 10;
            for (int k = 0; k < tries; ++k) {
                const double y = 1 - (2 * k + 1.) / tries, r = std::sqrt(1 - y * y), turn = 2.399963 * k + 6.283185 * random.uniform(), far = parent.reach * (.78 + .2 * random.uniform()), reach = parent.reach * (.34 + .2 * random.uniform());
                const Vec at{parent.at[0] + far * r * std::cos(turn), parent.at[1] + far * y, parent.at[2] + far * r * std::sin(turn)};
                if (outline.at(at).joined < -.6 * reach) continue;
                bool inside = false;
                for (const Grid& g : grids) inside = inside || g.hides(out, at, p);
                if (!inside) out.push_back({at, reach, parent.part, level});
            }
        }
        first = last;
    }
    return out;
}
} // namespace parametric::compose

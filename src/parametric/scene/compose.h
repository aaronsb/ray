#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

// Things composed of ready-made Gaussians. A few large parts give the outline.
// Each part is the unit ball under a linear map, so it may be stretched, turned
// and sheared, and it is filled with the small Gaussians of a model under the
// same map. One distance function over all parts then says which of the small
// ones are needed.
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
// A covariance S under a map A is A S A^T. It is kept as xx, xy, xz, yy, yz, zz.
inline void turnShape(const Map& a, const float* from, float* to) {
    const Map s{Vec{from[0], from[1], from[2]}, Vec{from[1], from[3], from[4]}, Vec{from[2], from[4], from[5]}}, half = chain(a, s);
    for (int i = 0, n = 0; i < 3; ++i)
        for (int j = i; j < 3; ++j) to[n++] = float(half[0][i] * a[0][j] + half[1][i] * a[1][j] + half[2][i] * a[2][j]);
}

// Negative inside, in the units of the parts.
class Outline {
  public:
    explicit Outline(double soft) : soft(soft) {}
    void add(const Vec& at, const Map& ball) { parts.push_back({at, inverse(ball)}); }
    // To one part alone. Exact at its surface and nearly right around it.
    double to(size_t part, const Vec& p) const {
        const Part& e = parts[part];
        const Vec u = times(e.back, {p[0] - e.at[0], p[1] - e.at[1], p[2] - e.at[2]});
        const double far = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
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
    struct Part { Vec at; Map back; };
    std::vector<Part> parts;
    double soft;
};

// How much of a small Gaussian of one part is needed: 0 where another part is
// nearer or the outline lies far above it, less where it sticks out. chance is a
// number from 0 to 1 of its own, which makes the borders soft. size is how far it
// reaches. deep is how thick a skin has to be so that nobody sees through.
struct Skin { double deep, blend, out; };
inline double needed(const Outline& outline, size_t part, const Vec& p, double size, double chance, const Skin& skin) {
    const double own = outline.to(part, p);
    const auto [joined, nearest] = outline.at(p);
    if (own - nearest > skin.blend * chance) return 0;
    if (joined < -(skin.deep * (.8 + .4 * chance) + size)) return 0;
    // A large piece near the surface would stand out like a ball, without the
    // small ones that belong on it.
    const double over = std::max(0., own + 2 * size - .4 * skin.out) / skin.out;
    return std::exp(-over * over);
}
} // namespace parametric::compose

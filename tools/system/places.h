#pragma once
// Where the bodies of a system stand. The data say how large an orbit is, how
// long and how much it leans, but not which way, nor where on it the body is. That is
// made up here from the name of the body, the same each time, so that the
// orbits tab and the sky in Ray show the same. Without Qt, for any program.
//
// Axes: y is up from the plane of reference, x and z lie in it, right-handed.
// Seen from above a body goes around, and turns, against the clock.
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace places {
constexpr double pi = 3.14159265358979323846;
using Vec = std::array<double, 3>;
inline Vec operator+(const Vec& a, const Vec& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
inline Vec operator-(const Vec& a, const Vec& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline Vec operator*(const Vec& a, double s) { return {a[0] * s, a[1] * s, a[2] * s}; }
inline double dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline Vec cross(const Vec& a, const Vec& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
inline double length(const Vec& a) { return std::sqrt(dot(a, a)); }
inline Vec unit(const Vec& a) { return a * (1 / length(a)); }

// An ellipse with what it goes around in one focus, at the origin. Angles in radians.
struct Path {
    double size = 1, eccentricity = 0, lean = 0; // size: half of the long axis
    double node = 0, nearest = 0, place = 0;     // where it rises through the plane, its nearest point from there, and where the body is
    double axis = 0;                             // which way the axis of the body leans
    Vec at(double turn) const {                  // turn: around the middle of the ellipse, 0 at the nearest point
        const double far = size * (std::cos(turn) - eccentricity), aside = size * std::sqrt(1 - eccentricity * eccentricity) * std::sin(turn);
        // In the plane of the orbit, from the line where it rises.
        const double c = std::cos(nearest), s = std::sin(nearest), u = c * far - s * aside, v = s * far + c * aside;
        // Leaned around that line, and turned. North is up, so ahead is -z.
        const double x = std::cos(node) * u - std::sin(node) * v * std::cos(lean), y = std::sin(node) * u + std::cos(node) * v * std::cos(lean);
        return {x, v * std::sin(lean), -y};
    }
    Vec body() const { return at(place); }
};

// What the data do not say: node, nearest, place and axis, from the name alone.
inline void invent(Path& path, std::string_view id) {
    std::uint64_t h = 14695981039346656037ull;
    for (const char c : id) h = (h ^ std::uint8_t(c)) * 1099511628211ull;
    const auto dice = [&] { // splitmix64
        std::uint64_t z = h += 0x9e3779b97f4a7c15ull;
        z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9ull, z = (z ^ z >> 27) * 0x94d049bb133111ebull;
        return 2 * pi * double((z ^ z >> 31) >> 11) / 9007199254740992.;
    };
    path.node = dice(), path.nearest = dice();
    const double mean = dice(); // evenly in time, so more often far out
    path.place = mean, path.axis = dice();
    for (int k = 0; k < 30; ++k) path.place -= (path.place - path.eccentricity * std::sin(path.place) - mean) / (1 - path.eccentricity * std::cos(path.place));
}

// The axis around which the body itself turns, of length 1, toward its north.
inline Vec axisOf(const Path& path, double tilt) {
    // Upright on the orbit, and from there down by the tilt toward a direction in its plane.
    const Vec up{std::sin(path.lean) * std::sin(path.node), std::cos(path.lean), std::sin(path.lean) * std::cos(path.node)};
    Path flat = path;
    flat.eccentricity = 0, flat.size = 1;
    return up * std::cos(tilt) + flat.at(path.axis) * std::sin(tilt);
}
} // namespace places

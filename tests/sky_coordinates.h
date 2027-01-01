#pragma once
// Spherical coordinates for the cloud projection checks.
#include "land/weather.h"
#include <cmath>
#include <cstdio>
#include <string>

namespace maps {
using parametric::Planet;
using parametric::Weather;
using Vec = Planet::Vec;

inline double dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline Vec cross(const Vec& a, const Vec& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
inline Vec unit(const Vec& a) { const double r = 1 / std::sqrt(dot(a, a)); return {a[0] * r, a[1] * r, a[2] * r}; }
// Longitude counts from +z toward +x, as in place.h.
inline Vec at(double lat, double lon) {
    const double r = M_PI / 180;
    return {std::cos(lat * r) * std::sin(lon * r), std::sin(lat * r), std::cos(lat * r) * std::cos(lon * r)};
}
// A place some meters to the east and north of another.
inline Vec beside(const Vec& from, double east, double north) {
    const Vec e = unit(cross({0, 1, 0}, from)), n = cross(from, e); // as in LandFrame
    Vec out;
    for (int k = 0; k < 3; ++k) out[k] = from[k] + (e[k] * east + n[k] * north) / Planet::radius;
    return unit(out);
}

} // namespace maps

#pragma once
#include <array>
#include <cmath>

// Latitude and longitude on a ball, the same for the viewer, the climate and
// maps. Both are in radians, positive to the north and to the east, which is
// where the ball turns. The axis is y, and longitude 0 lies toward +z.
namespace parametric::globe {
using Vec = std::array<double, 3>;
// The direction from the center, of length 1.
inline Vec direction(double latitude, double longitude) {
    return {std::cos(latitude) * std::sin(longitude), std::sin(latitude), std::cos(latitude) * std::cos(longitude)};
}
// Of a place at any distance from the center. A pole has longitude 0.
inline double latitude(const Vec& at) { return std::atan2(at[1], std::hypot(at[0], at[2])); }
inline double longitude(const Vec& at) { return at[0] == 0 && at[2] == 0 ? 0 : std::atan2(at[0], at[2]); }
} // namespace parametric::globe

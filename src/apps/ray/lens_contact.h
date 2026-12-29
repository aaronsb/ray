#pragma once
#include "sea_sample.h"
#include <algorithm>
#include <cmath>

namespace lens_contact {
// Only liquid above a wet bed with the wave packet for this surface.
// Like site-sample, this tests the resolved modes without subpixel variance.
inline bool immersed(const parametric::Planet& planet, const SeaPacket& packet, bool sea,
                     const LandFrame::Vec& up, double height) {
    const auto water = planet.water(up, 2, false);
    if (!water.wet() || height < water.level - water.depth) return false;
    const int lake = planet.lakeAt(up, water.level);
    if (lake < 0 && (!sea || planet.frozenSea() || water.level != planet.seaLevel())) return false;
    const auto modes = packet.modes(lake);
    if (!modes || modes->level != float(water.level)) return false;
    const auto wave = packet.resolved(up, 0, lake);
    return wave && height <= water.level + wave->height;
}

// Inverse metres at the camera. Integrating this 3D Gaussian along a
// line gives the optical depth of the puff in weather.h. Keep its full
// covariance, since even level sheets tilt in the axes of the planet.
// Three standard deviations cut off the infinite tails in clear air.
inline double extinction(const QVector3D& eye, const float* at, const float* shape, double area) {
    const float x = eye.x() - at[0], y = eye.y() - at[1], z = eye.z() - at[2];
    if (x*x > 9*shape[0] || y*y > 9*shape[3] || z*z > 9*shape[5]) return 0;
    const double a = shape[0], b = shape[1], c = shape[2], d = shape[3], e = shape[4], f = shape[5];
    const double xx = d*f-e*e, xy = c*e-b*f, xz = b*e-c*d, yy = a*f-c*c, yz = b*c-a*e, zz = a*d-b*b;
    const double det = a*xx + b*xy + c*xz;
    if (!(det > 0)) return 0;
    const double q = (xx*x*x + yy*y*y + zz*z*z + 2*(xy*x*y + xz*x*z + yz*y*z)) / det;
    constexpr double normal = .06349363593424097; // (2 pi)^(-3/2)
    return q >= 0 && q <= 9 ? normal * area * std::exp(-.5*q) / std::sqrt(det) : 0;
}
} // namespace lens_contact

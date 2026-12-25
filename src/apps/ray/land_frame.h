#pragma once
// Where a scene lies in its world. On a planet, the scene's origin is at
// height 0 below some place, y points up there, and north is -z. World
// coordinates are doubles. Nothing here needs a renderer.
#include "../../parametric/land/planet.h"
#include "../../parametric/transform.h"
#include <QVector3D>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace land_math {
using Vec = parametric::Planet::Vec;
inline double dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline Vec cross(const Vec& a, const Vec& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
inline Vec unit(const Vec& a) {
    const double n = std::sqrt(dot(a, a));
    return {a[0] / n, a[1] / n, a[2] / n};
}
template <class V> inline QVector3D narrow(const V& v) { return {float(v[0]), float(v[1]), float(v[2])}; }
// The turn that takes x, y and z to three directions.
inline parametric::Quat turnTo(const Vec& x, const Vec& y, const Vec& z) {
    const double trace = x[0] + y[1] + z[2];
    double q[4]; // x, y, z, w
    if (trace > 0) {
        const double s = 2 * std::sqrt(1 + trace);
        q[0] = (y[2] - z[1]) / s, q[1] = (z[0] - x[2]) / s, q[2] = (x[1] - y[0]) / s, q[3] = s / 4;
    } else if (x[0] > y[1] && x[0] > z[2]) {
        const double s = 2 * std::sqrt(1 + x[0] - y[1] - z[2]);
        q[0] = s / 4, q[1] = (y[0] + x[1]) / s, q[2] = (z[0] + x[2]) / s, q[3] = (y[2] - z[1]) / s;
    } else if (y[1] > z[2]) {
        const double s = 2 * std::sqrt(1 + y[1] - x[0] - z[2]);
        q[0] = (y[0] + x[1]) / s, q[1] = s / 4, q[2] = (z[1] + y[2]) / s, q[3] = (z[0] - x[2]) / s;
    } else {
        const double s = 2 * std::sqrt(1 + z[2] - x[0] - y[1]);
        q[0] = (z[0] + x[2]) / s, q[1] = (z[1] + y[2]) / s, q[2] = s / 4, q[3] = (x[1] - y[0]) / s;
    }
    return parametric::Quat{float(q[0]), float(q[1]), float(q[2]), float(q[3])}.normalized();
}
// Where a place in a tile lies in the scene, by a matrix of worldFromLocal(),
// which has three rows of four.
inline QVector3D placeIn(const float* m, const QVector3D& at) {
    return {m[0] * at.x() + m[1] * at.y() + m[2] * at.z() + m[3], m[4] * at.x() + m[5] * at.y() + m[6] * at.z() + m[7], m[8] * at.x() + m[9] * at.y() + m[10] * at.z() + m[11]};
}
// Whether the solid planet stands between a place in the scene and the sun.
// Heights count from its surface, below the origin of the scene.
inline bool behindPlanet(const QVector3D& p, const QVector3D& sun) {
    constexpr double r = parametric::Planet::radius;
    const double toward = double(p.x()) * sun.x() + double(p.y()) * sun.y() + double(p.z()) * sun.z() + r * sun.y();
    // How far the light passes from the middle, against the radius, both squared.
    return toward < 0 && double(p.x()) * p.x() + (p.y() + 2 * r) * p.y() + double(p.z()) * p.z() < toward * toward;
}
// The sheets of cloud in a cell of the cloud map as one number: their depth, height
// and spread along the light. cloud_cell.glsl reads it.
inline uint32_t packSheet(double depth, double height, double spread) {
    const auto whole = [](double x, double most) { return uint32_t(std::clamp(x, 0., most) + .5); };
    return whole(64 * std::log2(1 + 8 * depth), 1023) << 22 | whole(height / 20, 1023) << 12 | whole(120 * std::log2(1 + spread / 100), 4095);
}
} // namespace land_math

struct LandFrame {
    using Vec = parametric::Planet::Vec;
    Vec at{};
    Vec axis[3]{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}; // the scene's x, y and z
    parametric::Quat turn;
    void settle(); // works out the turn from the axes
    // The same scene as seen by the clouds, which the wind has turned around
    // the ball since the start.
    LandFrame blown(const Vec& around, double angle) const;
    static LandFrame above(const Vec& place);
    QVector3D turned(const Vec& v) const;
    QVector3D toScene(const Vec& world) const { return turned({world[0] - at[0], world[1] - at[1], world[2] - at[2]}); }
    Vec toWorld(QVector3D scene) const;
    QVector3D fromScene(const LandFrame& other, QVector3D direction) const; // how a direction of another frame reads here
    // How a camera of another frame looks from here, as the angles of an
    // orbit: azimuth, then elevation. Straight down has no azimuth, so what is
    // up in the picture helps.
    std::pair<float, float> anglesFrom(const LandFrame& other, QVector3D forward, QVector3D up) const;
};

inline LandFrame LandFrame::above(const Vec& place) {
    using namespace land_math;
    const Vec up = unit(place), side = cross({0, 1, 0}, up);
    const Vec east = dot(side, side) > 1e-18 ? unit(side) : Vec{1, 0, 0}; // no way leads east at a pole
    LandFrame f;
    for (int k = 0; k < 3; ++k) f.at[k] = up[k] * parametric::Planet::radius;
    f.axis[0] = east, f.axis[1] = up, f.axis[2] = cross(east, up);
    f.settle();
    return f;
}

inline void LandFrame::settle() {
    using namespace land_math;
    turn = turnTo({axis[0][0], axis[1][0], axis[2][0]}, {axis[0][1], axis[1][1], axis[2][1]}, {axis[0][2], axis[1][2], axis[2][2]});
}

inline LandFrame LandFrame::blown(const Vec& a, double angle) const {
    using namespace land_math;
    const double c = std::cos(angle), s = std::sin(angle);
    const auto back = [&](const Vec& v) {
        const Vec w = cross(v, a);
        const double along = dot(a, v) * (1 - c);
        return Vec{c * v[0] + s * w[0] + along * a[0], c * v[1] + s * w[1] + along * a[1], c * v[2] + s * w[2] + along * a[2]};
    };
    LandFrame f = *this;
    f.at = back(at);
    for (auto& v : f.axis) v = back(v);
    f.settle();
    return f;
}

inline QVector3D LandFrame::turned(const Vec& v) const {
    using land_math::dot;
    return {float(dot(axis[0], v)), float(dot(axis[1], v)), float(dot(axis[2], v))};
}

inline LandFrame::Vec LandFrame::toWorld(QVector3D scene) const {
    using namespace land_math;
    Vec out = at;
    for (int k = 0; k < 3; ++k)
        for (int j = 0; j < 3; ++j) out[k] += axis[j][k] * scene[j];
    return out;
}

inline QVector3D LandFrame::fromScene(const LandFrame& other, QVector3D d) const {
    using namespace land_math;
    Vec world{};
    for (int k = 0; k < 3; ++k)
        for (int j = 0; j < 3; ++j) world[k] += other.axis[j][k] * d[j];
    return turned(world);
}

inline std::pair<float, float> LandFrame::anglesFrom(const LandFrame& other, QVector3D forward, QVector3D up) const {
    const auto ahead = fromScene(other, forward), over = fromScene(other, up);
    const float elevation = std::clamp(-std::asin(std::clamp(ahead.y(), -1.f, 1.f)), -1.569f, 1.569f);
    const bool upright = std::hypot(ahead.x(), ahead.z()) > .01f;
    const auto level = upright ? ahead : ahead.y() < 0 ? over : -over;
    return {std::atan2(-level.x(), -level.z()), elevation};
}

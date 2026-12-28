// The scene moves around a planet and nothing in the picture may change.
#include "../src/apps/ray/land_frame.h"
#include <cstdio>

using Vec = LandFrame::Vec;
using parametric::Planet;

#define CHECK(expr)                                                              \
    do {                                                                         \
        if (!(expr)) return fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #expr), 1; \
    } while (0)

namespace {
double apart(const Vec& a, const Vec& b) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }
} // namespace

int main() {
    const double r = Planet::radius;
    const LandFrame start = LandFrame::above(Planet::start);
    for (const Vec& place : {Planet::start, Vec{r, 0, 0}, Vec{0, r, 0}, Vec{0, -r, 0}, Vec{3, r, 1}, Vec{-r, r, r}}) {
        const auto f = LandFrame::above(place);
        CHECK(f.withinColumn(f.toWorld({100, 5000000, -100})));
        CHECK(!f.withinColumn(f.toWorld({40000, 5000000, 40000})));
        CHECK(!f.withinColumn(f.toWorld({0, -50001, 0})));
        CHECK(!f.withinColumn(f.toWorld({0, 7000000, 0})));
        // The axes are square to each other, up leads away from the center.
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) CHECK(std::abs(land_math::dot(f.axis[i], f.axis[j]) - (i == j)) < 1e-12);
        CHECK(std::abs(land_math::dot(f.at, f.axis[1]) - r) < 1e-6);
        CHECK(apart(land_math::cross(f.axis[0], f.axis[1]), f.axis[2]) < 1e-12);
        // There and back, to what a float holds.
        for (const QVector3D& p : {QVector3D(0, 0, 0), QVector3D(1234.5f, 678.9f, -2345.6f), QVector3D(-20000, 400000, 100)})
            CHECK((f.toScene(f.toWorld(p)) - p).length() <= 1e-6f * p.length());
        // The quaternion does the same as the axes.
        float m[9];
        f.turn.toMatrix(m);
        const Vec d{.3, -.5, .7};
        const auto a = f.turned(d);
        for (int k = 0; k < 3; ++k) CHECK(std::abs(m[3 * k] * d[0] + m[3 * k + 1] * d[1] + m[3 * k + 2] * d[2] - a[k]) < 1e-6);
    }
    // Wind from the west for an hour, seen from the ground.
    const Vec axis = land_math::unit(land_math::cross(start.axis[1], start.axis[0]));
    const auto sky = start.blown(axis, 36000 / r);
    const auto cloud = start.toWorld({100, 2000, 300});
    const auto now = sky.toScene(cloud);
    CHECK((now - QVector3D(100 + 36000 * float(1 + 2000 / r), 2000 - 36000 * 36000 / float(2 * r), 300)).length() < 3);
    printf("Land frame: all checks passed\n");
    return 0;
}

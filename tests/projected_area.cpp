// The area that splats of a landscape fill, against triangles taken through a
// pinhole corner by corner. The formula is the one that the shader compiles.
#include "../shaders/includes/projected_area.glsl"

#include <QVector3D>
#include <cmath>
#include <cstdio>
#include <random>

int main() {
    int bad = 0;
    const auto check = [&](bool ok, const char* what, double found) {
        if (!ok) printf("wrong: %s, %.4f\n", what, found), ++bad;
    };
    const float focal = 1246; // a picture of 997 lines through a lens of 30 mm
    std::mt19937 random(7);
    std::normal_distribution<float> any;
    const auto direction = [&] { return QVector3D(any(random), any(random), any(random)).normalized(); };
    // The view goes along z.
    const auto pixel = [&](const QVector3D& p) { return QVector3D(p.x(), p.y(), 0) * (focal / p.z()); };

    for (const float slope : {0.f, .35f, .65f, 1.f, 2.f}) {
        const float across = .8f * slope, up = .6f * slope;
        double worst = 0, exact = 0, scattered = 0;
        const int pieces = 200000;
        for (int i = 0; i < pieces; ++i) {
            const QVector3D n = direction(), u = QVector3D::crossProduct(n, direction()).normalized(), v = QVector3D::crossProduct(n, u);
            const float depth = 100, size = .05f;
            const QVector3D at(across * depth, up * depth, depth);
            const QVector3D a = at + size * u, b = at + size * (-.5f * u + .8f * v), c = at + size * (-.5f * u - .8f * v);
            const auto ab = pixel(b) - pixel(a), ac = pixel(c) - pixel(a);
            const double seen = .5 * std::abs(double(ab.x()) * ac.y() - double(ab.y()) * ac.x());
            const float area = .5f * QVector3D::crossProduct(b - a, c - a).length(), facing = std::abs(QVector3D::dotProduct(n, at.normalized()));
            // Edge-on, a triangle is a line, and rounding is all that is left.
            if (facing > .1f) worst = std::max(worst, std::abs(projectedArea(area, facing, at.length(), depth, focal) / seen - 1));
            exact += seen;
            scattered += projectedArea(area, .5f, at.length(), depth, focal);
        }
        check(worst < .02, "a flat piece covers what its corners say", worst);
        check(std::abs(scattered / exact - 1) < .01, "pieces that face any way show half of their area", scattered / exact);
    }
    // The same piece at the same range fills the same part of the view, wherever
    // the camera turns. A pixel at this slope sees 1/(1+slope^2)^1.5 as much.
    const float middle = projectedArea(1, .7f, 50, 50, focal);
    for (const float slope : {.35f, .65f, 1.f, 2.f}) {
        const float stretch = std::hypot(1.f, slope), side = projectedArea(1, .7f, 50, 50 / stretch, focal);
        check(std::abs(side / (stretch * stretch * stretch) / middle - 1) < 1e-4f, "a turn of the camera changes nothing", side / middle);
    }
    return bad != 0;
}

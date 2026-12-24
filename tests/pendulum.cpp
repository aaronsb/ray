// The pendant: one stiff body that hangs from a point. Its period follows from
// its length, its shape and gravity, and it must not swing any higher by itself.
#include "../src/apps/ray/physics.h"
#include <cmath>
#include <cstdio>
#include <string>

static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) ++failures, printf("FAILED: %s\n", what);
}
struct Swing { double period, first, last, low; };
// Seconds from one side to the same again, over some 20 s, and how far it goes
// at the start and at the end, in scene units.
static Swing swing(double unit, double length, double heading, double speed) {
    parametric::SceneData scene;
    const std::string text = "(physics on (meters-per-unit " + std::to_string(unit) + ") (gravity 0 -9.81 0))(material red (type diffuse) (rgb 1 0 0))"
        "(body stone (shape sphere) (material red))(pendulum (body stone) (anchor 0 2 0) (chain red) (length " + std::to_string(length) +
        ") (speed " + std::to_string(speed) + ") (heading " + std::to_string(heading) + ") (variation 0) (damping 0) (angular-damping 0))";
    if (!parametric::SceneLoader::loadString(text, scene)) return printf("The scene does not load\n"), ++failures, Swing{};
    PhysicsWorld world(scene.physics);
    const auto at = [&] {
        const auto t = world.instances().at(0).transform;
        return std::array<double, 3>{heading ? t.pz : t.px, t.py, 0};
    };
    Swing out{};
    double before = at()[0], start = 0, end = 0, most = 0;
    int turns = -1;
    constexpr int steps = 2400;
    out.low = 1e9;
    for (int i = 1; i <= steps; ++i) {
        world.advance(1. / 120 + 1e-9);
        const auto now = at();
        out.low = std::min(out.low, now[1]);
        most = std::max(most, std::abs(now[0]));
        if (before < 0 && now[0] >= 0) {
            const double when = (i - now[0] / (now[0] - before)) / 120;
            if (++turns) end = when;
            else start = when;
            if (turns == 1) out.first = most;
            out.last = most, most = 0;
        }
        before = now[0];
    }
    out.period = turns > 0 ? (end - start) / turns : 0;
    return out;
}

int main() {
    // Bullet's ball has a mass of 1 and a radius of .33 units.
    constexpr double inertia = .4 * .33 * .33, small = .08;
    for (const double unit : {1., .3})
        for (const double length : {1.6, 2.4}) {
            const double g = 9.81 / unit;
            const double plain = 2 * M_PI * std::sqrt((length * length + inertia) / (g * length));
            // To the side a spring helps, see PhysicsWorld.
            const double side = 2 * M_PI * std::sqrt((length * length + inertia) / (g * length + 1.25 / unit * length * length));
            const auto a = swing(unit, length, 0, small / std::sqrt(unit)), b = swing(unit, length, 90, small / std::sqrt(unit));
            printf("%.1f units long at %.1f m a unit: %.4f s, %.4f by calculation. To the side %.4f s, and %.4f\n", length, unit, a.period, plain, b.period, side);
            check(std::abs(a.period / plain - 1) < .005 && std::abs(b.period / side - 1) < .005, "it swings as fast as it should");
            check(a.last < 1.01 * a.first && b.last < 1.01 * b.first && a.last > .5 * a.first, "it swings no further than before");
            check(a.low > 2 - length - .005, "and its chain does not get longer");
        }
    if (failures) return printf("%d failed\n", failures), 1;
    printf("pendulum ok\n");
}

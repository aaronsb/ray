// The depth over a cloud against the ground below it, from close by to far out.
// It compiles the code of the shaders.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>

namespace {
struct vec2 { float x, y; };
struct vec3 { float x, y, z; vec3(float a) : x(a), y(a), z(a) {} vec3(float a, float b, float c) : x(a), y(b), z(c) {} };
float clamp(float v, float lo, float hi) { return std::min(std::max(v, lo), hi); }
float max(float a, float b) { return a > b ? a : b; }
float sqrt(float v) { return std::sqrt(v); }
#include "../shaders/includes/splat_lean.glsl"

constexpr double R = 6371000;
int bad = 0;
void check(bool ok, const char* what) { if (!ok) ++bad, printf("FAILED: %s\n", what); }

// A flat cloud over the ball, at an angle from the middle of the disc. The view is
// from so far that all rays are parallel. x points along the slope, z away from the
// eye, and a pixel spans so many meters.
struct Sheet {
    double angle, height, wide, tall, pixel;
    // The mean height of a bent sheet, and what the shader lifts it by.
    double level(bool lifted) const { const double w = wide * wide; return R + height - w / R - w * w / (R * R * R) + (lifted ? bentDown(float(2 * w), float(R)) : 0); }
    double middle(bool lifted) const { return -level(lifted) * std::cos(angle); }
    double ground(double x) const { const double s = R * std::sin(angle) + x; return s < R ? -std::sqrt(R * R - s * s) : 1e30; }
    vec3 lean() const {
        const double c = std::cos(angle), s = std::sin(angle), w = wide * wide, t = tall * tall;
        const double xx = w * c * c + t * s * s, zz = w * s * s + t * c * c, xz = (w - t) * s * c; // x across, z deep
        return splatLean({float(xz / pixel), 0}, float(xx / pixel / pixel), 0, float(w / pixel / pixel), float(zz));
    }
    // The share of it that is not below the ground, over the pixels that show it.
    double seen(bool leaning) const {
        const vec3 l = leaning ? lean() : vec3(0.f);
        const double x0 = level(leaning) * std::sin(angle) - R * std::sin(angle), z = middle(leaning), sigma = std::sqrt(std::pow(wide * std::cos(angle), 2) + std::pow(tall * std::sin(angle), 2) + .3 * pixel * pixel) / pixel;
        double sum = 0, all = 0;
        for (double shift = -.45; shift < .5; shift += .1)
            for (int k = -int(3 * sigma) - 1; k <= int(3 * sigma) + 1; ++k) {
                const double at = k + shift, w = std::exp(-.5 * at * at / sigma / sigma);
                all += w;
                if (leaningDepth(float(z), l, {float(at), 0}) <= ground(x0 + at * pixel)) sum += w;
            }
        return sum / all;
    }
};
} // namespace

int main() {
    // From 400 km to a million kilometers, for pieces from half a pixel to three.
    double least = 1, before = 1;
    for (const double pixel : {400., 1e4, 7e4, 6e5, 1.3e6})
        for (const double size : {.5, 1., 3.})
            for (const double degrees : {5., 20., 40., 60.}) {
                const Sheet s{degrees * M_PI / 180, 4000, std::max(1500., size * pixel), 400, pixel};
                if (s.wide > 1.4e6) continue; // about the widest from a million kilometers
                least = std::min(least, s.seen(true)), before = std::min(before, s.seen(false));
            }
    printf("At least %.0f %% of a cloud 4 km up shows, with one depth for each it was %.0f %%\n", 100 * least, 100 * before);
    // Pieces of half a pixel are drawn wider than they are, and at a steep slant the
    // rim of that lies beyond their own reach.
    check(least > .95, "a cloud above the ground shows");
    check(before < .7, "the test sees the fault");
    // The far side of the ball stays hidden, also close to the edge.
    bool hidden = true;
    for (const double pixel : {1e4, 7e4})
        for (double degrees = 0; degrees < 80; degrees += 5) {
            const Sheet s{degrees * M_PI / 180, 4000, pixel, 400, pixel};
            vec3 l = s.lean();
            l.x = -l.x;
            for (int k = -3; k <= 3; ++k) hidden &= leaningDepth(float(-s.middle(true)), l, {float(k), 0}) > s.ground(k * pixel);
        }
    check(hidden, "clouds on the far side stay hidden");
    // Close by: a cloud of any shape 5 km away. The exact mean depth along a ray u from
    // the eye is (u A d) / (u A u), with d its middle and A the inverse of its
    // covariance. A hill that stands half a deviation before that place hides it.
    std::mt19937 random(5);
    std::uniform_real_distribution<double> any(-1, 1);
    int wrong = 0, early = 0;
    for (int k = 0; k < 200000; ++k) {
        const double wide = 150 * std::pow(2., any(random)), tall = wide * (.3 + .25 * any(random)), tilt = 1.5 * any(random), focal = 1000, far = 5000;
        const double c = std::cos(tilt), s = std::sin(tilt), w = wide * wide, h = tall * tall, xx = w * c * c + h * s * s, zz = w * s * s + h * c * c, xz = (w - h) * s * c, det = xx * zz - xz * xz;
        const double at = 2.5 * std::sqrt(xx) * any(random), u = at / far, deep = std::sqrt(zz);
        const double exact = far * (xx - xz * u) / det / ((zz * u * u - 2 * xz * u + xx) / det);
        const double pixel = far / focal, found = leaningDepth(float(far), splatLean({float(xz / pixel), 0}, float(xx / pixel / pixel), 0, float(w / pixel / pixel), float(zz)), {float(at / pixel), 0});
        wrong += found < exact - .5 * deep, early += found > exact + .5 * deep;
    }
    printf("Close by %d of 200000 places lie half a deviation too near, %d too far\n", wrong, early);
    check(!wrong && !early, "a cloud behind a hill stays behind it");
    const vec3 round = splatLean({0, 0}, 9, 0, 9, 100);
    check(round.x == 0 && round.y == 0, "a round puff does not lean");
    if (bad) return printf("%d failed\n", bad), 1;
    printf("splat lean ok\n");
}

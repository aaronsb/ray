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
    double middle(bool lifted) const { return -(R + height - (lifted ? 0 : wide * wide / R)) * std::cos(angle); }
    double ground(double x) const { const double s = R * std::sin(angle) + x; return s < R ? -std::sqrt(R * R - s * s) : 1e30; }
    vec3 lean() const {
        const double c = std::cos(angle), s = std::sin(angle), w = wide * wide, t = tall * tall;
        const double xx = w * c * c + t * s * s, zz = w * s * s + t * c * c, xz = (w - t) * s * c; // x across, z deep
        return splatLean({float(xz / pixel), 0}, float(xx / pixel / pixel), 0, float(w / pixel / pixel), float(zz));
    }
    // The share of it that is not below the ground, over the pixels that show it.
    double seen(bool leaning) const {
        const vec3 l = leaning ? lean() : vec3(0.f);
        const double x0 = (R + height) * std::sin(angle) - R * std::sin(angle), z = middle(leaning), sigma = std::sqrt(std::pow(wide * std::cos(angle), 2) + std::pow(tall * std::sin(angle), 2) + .3 * pixel * pixel) / pixel;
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
    for (const double pixel : {400., 1e4, 7e4, 6e5})
        for (const double size : {.5, 1., 3.})
            for (const double degrees : {5., 20., 40., 60.}) {
                const Sheet s{degrees * M_PI / 180, 4000, std::max(1500., size * pixel), 400, pixel};
                if (s.wide > 1e6) continue;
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
    // Close by: a hill 2 km away, a cloud 5 km away. No place of it comes before the
    // hill, whatever its shape, and a round one does not lean at all.
    std::mt19937 random(5);
    std::uniform_real_distribution<float> any(-1, 1);
    bool behind = true;
    for (int k = 0; k < 200000; ++k) {
        const float wide = 400 * std::pow(2.f, any(random)), tall = wide * (.3f + .3f * any(random)), tilt = 1.57f * any(random), pixel = 5;
        const float c = std::cos(tilt), s = std::sin(tilt), xx = wide * wide * c * c + tall * tall * s * s, zz = wide * wide * s * s + tall * tall * c * c;
        const vec3 l = splatLean({(wide * wide - tall * tall) * s * c / pixel, 0}, xx / pixel / pixel, 0, wide * wide / pixel / pixel, zz);
        behind &= leaningDepth(5000 + 4 * wide, l, {4.2f * std::sqrt(xx) / pixel * any(random), 0}) > 2000;
    }
    check(behind, "a cloud behind a hill stays behind it");
    const vec3 round = splatLean({0, 0}, 9, 0, 9, 100);
    check(round.x == 0 && round.y == 0, "a round puff does not lean");
    if (bad) return printf("%d failed\n", bad), 1;
    printf("splat lean ok\n");
}

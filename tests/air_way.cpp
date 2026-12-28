// The air on a straight way over a round planet, against a sum in small steps
// along the true way. The functions are those that the shader compiles.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>

// What the shader has built in.
struct vec3 { float x, y, z; vec3(float a, float b, float c) : x(a), y(b), z(c) {} };
static vec3 operator+(vec3 a, vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static float sqrt(float x) { return std::sqrt(x); }
static float exp(float x) { return std::exp(x); }
using std::abs;
static float min(float a, float b) { return std::min(a, b); }
static float max(float a, float b) { return std::max(a, b); }
static float clamp(float x, float a, float b) { return std::clamp(x, a, b); }
#include "../shaders/includes/air_way.glsl"

const double radius = 6371000, airTop = 100000;
struct Way { double molecules = 0, haze = 0, ozone = 0; };

// far is the distance from the height a to the height b, past as in airWay().
static Way summed(double b, double past, double far, double gasHeight = 8000, double radius = ::radius) {
    const double end = b * (2 * radius + b), inside = past * past - end + airTop * (2 * radius + airTop);
    Way way;
    if (inside <= 0) return way;
    const double from = std::clamp(past - std::sqrt(inside), 0., far), to = std::clamp(past + std::sqrt(inside), 0., far), low = std::clamp(past, from, to);
    const int steps = 800; // short near the lowest place
    for (const double size : {from - low, to - low})
        for (int k = 0; k < steps && size != 0; ++k) {
            const double x0 = double(k) / steps, x1 = double(k + 1) / steps, u = low + size * .5 * (x0 * x0 + x1 * x1);
            const double more = end + u * (u - 2 * past), h = more / (std::sqrt(radius * radius + more) + radius), step = std::fabs(size) * (x1 * x1 - x0 * x0);
            way.molecules += step * std::exp(-std::max(h, 0.) / gasHeight);
            way.haze += step * std::exp(-std::max(h, 0.) / 1200);
            way.ozone += step * std::max(0., 1 - std::fabs(h - 25000) / 15000);
        }
    return way;
}
// What is left of the red, green and blue of a surface, as in throughAir(), of 255.
static double left(Way w, int color) {
    static const double blue[] = {5.802e-6, 13.558e-6, 33.1e-6}, ozone[] = {1.9e-6, 1.6e-6, .17e-6}, haze = .000025;
    return 255 * std::exp(-(blue[color] * w.molecules + haze * w.haze + ozone[color] * w.ozone));
}
static Way fast(double a, double b, double past, double far) {
    const vec3 w = airWay(float(a), float(b), float(past), float(far), float(radius));
    return {w.x, w.y, w.z};
}
static double off(double a, double b, double past, double far) {
    const Way right = summed(b, past, far), now = fast(a, b, past, far);
    double worst = 0;
    for (int color = 0; color < 3; ++color) worst = std::max(worst, std::fabs(left(now, color) - left(right, color)));
    return std::isfinite(now.molecules + now.haze + now.ozone) ? worst : 255;
}

int main() {
    int bad = 0;
    // Compare the actual shader path to numerical quadrature at the datum,
    // including an orbital limb and a path past the top of the column.
    const double columns[][2] = {{radius,1000.}, {radius,5684.93}, {radius,20000.},
                                 {10090199.,3159.57}, {500000.,10000.}, {20000000.,20000.}};
    for (auto [r,h] : columns) {
        double worst = 0;
        for (int step = 0; step <= 80; ++step) {
            const double mu = step / 80.;
            const double a = 240000, b = 0, past = -r * mu;
            const double far = past + std::sqrt(past*past + a*(2*r+a));
            const double measured = gasWay(a,b,past,far,r,h,airTop);
            const double reference = summed(b,past,far,h,r).molecules;
            // Bound absolute transmission error for every optical depth,
            // using x exp(-x) <= 1/e. Compare the same light scale as below.
            const double least = std::min(measured, reference);
            if (!(least > 0) || !std::isfinite(measured)) ++bad;
            worst = std::max(worst,255 * std::abs(measured-reference) / (std::exp(1.) * least));
        }
        printf("gas, R %.0f m, H %.2f m: transmission error at most %.3f of 255\n",r,h,worst);
        if (worst > 1. || gasWay(120000,110000,-r,10000,r,h,airTop) != 0) ++bad;
    }
    std::mt19937 random(7);
    std::uniform_real_distribution<double> any;
    // Land and clouds from everywhere, up to the horizon.
    const char* from[] = {"below 20 km", "up to 100 km", "from space"};
    for (int kind = 0; kind < 3; ++kind) {
        double worst = 0, high = 0, away = 0;
        for (int k = 0; k < 6000; ++k) {
            const double b = (k % 2 ? 3000 : 14000) * any(random), a = kind == 0 ? 20000 * std::pow(any(random), 2) : kind == 1 ? airTop * any(random) : std::pow(10, 5 + 4 * any(random));
            const double ra = radius + a, rb = radius + b, turn = (std::acos(radius / ra) + std::acos(radius / rb)) * std::pow(any(random), kind == 2 ? .5 : 2);
            const double far = std::sqrt((ra - rb) * (ra - rb) + 4 * ra * rb * std::pow(std::sin(turn / 2), 2));
            if (far < .1) continue;
            const double wrong = off(a, b, (rb * rb + far * far - ra * ra) / (2 * far), far);
            if (wrong > worst) worst = wrong, high = a, away = far;
        }
        printf("air, eye %s: right to %.2f of 255, worst from %.0f m at %.0f km\n", from[kind], worst, high, away / 1000);
        if (worst > 1) printf("FAILED: the air is wrong\n"), ++bad;
    }
    // The ground from 12,700 km, where the line of sight stands so far from straight up.
    for (const double angle : {0., 30., 60., 75., 85., 89., 90.}) {
        const double c = std::cos(angle * M_PI / 180), ra = radius + 12.7e6, far = -radius * c + std::sqrt(radius * radius * c * c + ra * ra - radius * radius);
        const double wrong = off(12.7e6, 0, -radius * c, far);
        const Way w = fast(12.7e6, 0, -radius * c, far);
        printf("from 12,700 km, %2.0f degrees from straight up: %.0f %.0f %.0f of 255 are left\n", angle, left(w, 0), left(w, 1), left(w, 2));
        if (wrong > 1) printf("FAILED: wrong by %.2f\n", wrong), ++bad;
    }
    return bad != 0;
}

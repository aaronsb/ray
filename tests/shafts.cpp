// Shafts of light below broken clouds, against a sum over 2,000 places on each
// ray. The way from the shadow map to the light is the one that the shaders
// compile. One lookup for each step, as it was before, has to fail here: then
// shafts turn into puffs that move along with the camera.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

namespace glsl {
// What shafts.glsl uses of GLSL.
struct vec2 {
    float x, y;
    vec2(double a, double b) : x(float(a)), y(float(b)) {}
};
struct vec3 {
    float x = 0, y = 0, z = 0;
    vec3() = default;
    explicit vec3(double a) : x(float(a)), y(x), z(x) {}
    vec3(double a, double b, double c) : x(float(a)), y(float(b)), z(float(c)) {}
};
struct vec4 {
    float x = 0, y = 0, z = 0, w = 0;
    vec4() = default;
    explicit vec4(double a) : x(float(a)), y(x), z(x), w(x) {}
    vec4(double a, double b, double c, double d) : x(float(a)), y(float(b)), z(float(c)), w(float(d)) {}
};
inline vec3 operator*(float s, const vec3& v) { return {s * v.x, s * v.y, s * v.z}; }
inline vec3 operator+(const vec3& a, const vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
template <class F> vec4 each(const vec4& a, const vec4& b, F&& f) { return {f(a.x, b.x), f(a.y, b.y), f(a.z, b.z), f(a.w, b.w)}; }
inline vec4 operator+(const vec4& a, const vec4& b) { return each(a, b, [](float p, float q) { return p + q; }); }
inline vec4 operator-(const vec4& a, const vec4& b) { return each(a, b, [](float p, float q) { return p - q; }); }
inline vec4 operator*(const vec4& a, const vec4& b) { return each(a, b, [](float p, float q) { return p * q; }); }
inline vec4 operator/(const vec4& a, const vec4& b) { return each(a, b, [](float p, float q) { return p / q; }); }
inline vec4 operator+(double a, const vec4& b) { return vec4(a) + b; }
inline vec4 operator-(double a, const vec4& b) { return vec4(a) - b; }
inline vec4 operator*(double a, const vec4& b) { return vec4(a) * b; }
inline vec4 operator/(double a, const vec4& b) { return vec4(a) / b; }
inline vec4 operator/(const vec4& a, double b) { return a / vec4(b); }
inline vec4 exp(const vec4& a) { return each(a, a, [](float p, float) { return std::exp(p); }); }
inline vec4 min(const vec4& a, const vec4& b) { return each(a, b, [](float p, float q) { return std::min(p, q); }); }
inline vec4 clamp(const vec4& a, double lo, double hi) { return each(a, a, [&](float p, float) { return std::min(std::max(p, float(lo)), float(hi)); }); }
inline float dot(const vec4& a, const vec4& b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
inline float exp(float x) { return std::exp(x); }
inline float log(float x) { return std::log(x); }
inline float pow(float x, float y) { return std::pow(x, y); }
inline float sqrt(float x) { return std::sqrt(x); }
inline float abs(float x) { return std::fabs(x); }
inline float min(float a, float b) { return std::min(a, b); }
inline float max(float a, float b) { return std::max(a, b); }
inline float clamp(float x, float a, float b) { return std::min(std::max(x, a), b); }
#include "../shaders/includes/field/shafts.glsl"
}

using Vec = std::array<double, 3>;
static double dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static Vec cross(const Vec& a, const Vec& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
static Vec unit(const Vec& a) { const double n = std::sqrt(dot(a, a)); return {a[0] / n, a[1] / n, a[2] / n}; }
static Vec along(const Vec& o, const Vec& d, double t) { return {o[0] + t * d[0], o[1] + t * d[1], o[2] + t * d[2]}; }

// A sky of heaps in a map seen from the sun, as fillClouds() makes it: all over
// the place, or in two banks before the sun, one far behind the other.
struct Sky {
    static constexpr int side = 1024;
    static constexpr double cell = 80, half = side * cell / 2;
    Vec sun, u, v;
    struct Cell { float depth = 0, place = 0, wide = 0; };
    std::vector<Cell> cells;
    Sky(double elevation, bool banks) : sun{0, std::sin(elevation), std::cos(elevation)}, cells(size_t(side) * side) {
        u = unit(cross({1e-4, 1, 0}, sun)), v = cross(sun, u);
        std::vector<double> squares(cells.size()), places(cells.size());
        std::mt19937 random(5);
        std::uniform_real_distribution<double> any;
        for (int k = 0; k < (banks ? 500 : 4500); ++k) {
            const double size = 120 + 380 * std::pow(any(random), 3), depth = 3 + 25 * any(random);
            const double z = !banks ? (any(random) - .5) * 1.3e5 : k % 2 ? 8000 + 5000 * any(random) : 22000 + 10000 * any(random);
            const Vec at{(any(random) - .5) * (banks ? 7e4 : 1.3e5), 1500 + size + (banks ? 2200 : 600) * any(random), z};
            const double a = (dot(at, u) + half) / cell - .5, b = (dot(at, v) + half) / cell - .5, w = size / cell;
            for (int j = std::max(0, int(b - 3 * w)); j <= std::min(side - 1, int(b + 3 * w)); ++j)
                for (int i = std::max(0, int(a - 3 * w)); i <= std::min(side - 1, int(a + 3 * w)); ++i) {
                    const double t = depth * std::exp(-.5 * ((i - a) * (i - a) + (j - b) * (j - b)) / (w * w)), place = dot(at, sun);
                    if (t < 1e-4) continue;
                    const size_t c = size_t(j) * side + i;
                    cells[c].depth += float(t), places[c] += t * place, squares[c] += t * (place * place + size * size);
                }
        }
        for (size_t c = 0; c < cells.size(); ++c)
            if (const double d = cells[c].depth; d > 0) cells[c].place = float(places[c] / d), cells[c].wide = float(std::sqrt(std::max(25., squares[c] / d - places[c] / d * places[c] / d)));
    }
    // Four cells around a place on the map, and their weights.
    template <class Each> bool around(double pu, double pv, Each&& each) const {
        const double a = (pu + half) / cell - .5, b = (pv + half) / cell - .5;
        const int i = int(std::floor(a)), j = int(std::floor(b));
        if (i < 0 || j < 0 || i >= side - 1 || j >= side - 1) return false;
        for (int k = 0; k < 4; ++k) each(cells[size_t(j + (k >> 1)) * side + i + (k & 1)], (k & 1 ? a - i : 1 - a + i) * (k >> 1 ? b - j : 1 - b + j));
        return true;
    }
    // The share of the sun at a place, as cloudToward() finds it.
    double light(const Vec& p) const {
        double above = 0;
        const double place = dot(p, sun);
        around(dot(p, u), dot(p, v), [&](const Cell& c, double w) {
            if (c.depth > 0) above += w * c.depth / (1 + std::exp(std::min(40., 1.7 * (place - c.place) / c.wide)));
        });
        return std::exp(-above);
    }
};

// Running sums along lines from an eye, as pass 35 makes them.
struct Lines {
    const Sky& sky;
    double eu, ev, from, turn;
    glsl::ShaftReach reach;
    struct Sum { glsl::vec4 low, high; };
    std::vector<Sum> sums;
    static constexpr float base = 1500;
    Lines(const Sky& s, const Vec& eye, double from, double width) : sky(s), eu(dot(eye, s.u)), ev(dot(eye, s.v)), from(from), turn(width / (glsl::shaftLines - 1)), 
        reach(glsl::shaftReach(float(std::hypot(eu, ev)), float(Sky::half))), sums(size_t(glsl::shaftLines) * (glsl::shaftSamples + 1)) {
        for (int i = 0; i < glsl::shaftLines; ++i) {
            const double cu = std::cos(from + turn * i), cv = std::sin(from + turn * i);
            Sum sum;
            for (int k = 0; k < glsl::shaftSamples; ++k) {
                const float a = glsl::shaftPlace(reach, float(k) / glsl::shaftSamples), b = glsl::shaftPlace(reach, float(k + 1) / glsl::shaftSamples);
                add(sum, eu + .5 * (a + b) * cu, ev + .5 * (a + b) * cv, b - a);
                sums[size_t(i) * (glsl::shaftSamples + 1) + k + 1] = sum;
            }
        }
    }
    void add(Sum& sum, double pu, double pv, float size) const {
        glsl::vec4 low, high;
        sky.around(pu, pv, [&](const Sky::Cell& c, double w) {
            if (c.depth <= 0) return;
            const float middle = float(pu * sky.u[1] + pv * sky.v[1] + c.place * sky.sun[1]) - base, soft = float(c.wide * sky.sun[1]);
            low = low + glsl::depthOver(float(w * c.depth), (glsl::shadeLow - glsl::vec4(middle)) / soft);
            high = high + glsl::depthOver(float(w * c.depth), (glsl::shadeHigh - glsl::vec4(middle)) / soft);
        });
        sum.low = sum.low + size * (1 - glsl::exp(-1 * low)), sum.high = sum.high + size * (1 - glsl::exp(-1 * high));
    }
    Sum upTo(double line, double r) const {
        const int i = std::clamp(int(line), 0, glsl::shaftLines - 2);
        const float x = glsl::shaftWhere(reach, float(r)) * glsl::shaftSamples, f = float(line - i);
        const int k = std::min(int(x), glsl::shaftSamples - 1);
        const float a = glsl::shaftPlace(reach, float(k) / glsl::shaftSamples), b = glsl::shaftPlace(reach, float(k + 1) / glsl::shaftSamples), g = std::clamp((float(r) - a) / (b - a), 0.f, 1.f);
        const auto* s = &sums[size_t(i) * (glsl::shaftSamples + 1) + k];
        Sum out;
        for (int q = 0; q < 4; ++q) {
            const auto& c = s[(q & 1 ? glsl::shaftSamples + 1 : 0) + (q >> 1)];
            const float w = (q & 1 ? f : 1 - f) * (q >> 1 ? g : 1 - g);
            out.low = out.low + w * c.low, out.high = out.high + w * c.high;
        }
        return out;
    }
    double light(const Vec& eye, const Vec& dir, double a, double b) const {
        const double du = dot(dir, sky.u), dv = dot(dir, sky.v), across = std::hypot(du, dv);
        double angle = std::atan2(dv, du) - from;
        angle -= 2 * M_PI * std::floor(angle / (2 * M_PI));
        double r0 = a * across, r1 = b * across;
        if (r1 - r0 < Sky::cell) r0 = std::max(0., (r0 + r1 - Sky::cell) / 2), r1 = r0 + Sky::cell;
        const auto p = upTo(angle / turn, r0), q = upTo(angle / turn, r1);
        const float size = float(r1 - r0), low = float(eye[1] + a * dir[1]) - base, high = float(eye[1] + b * dir[1]) - base;
        const auto w = glsl::shadeWeights(low, high, 18900);
        return 1 - std::clamp((glsl::dot(w.low, q.low - p.low) + glsl::dot(w.high, q.high - p.high)) / size, 0.f, 1.f);
    }
};

// Light from haze that thins out over 1.2 km, up to a distance: what is lost to
// haze and to clear air in a meter, and the light that comes from all around.
struct Air { double haze = 2.5e-5, clear = 6e-6, around = .25; } air;
template <class Lit> static double follow(const Vec& eye, const Vec& dir, double a, double b, double& left, Lit&& lit) {
    const double lost = air.haze * std::exp(-std::max(0., eye[1] + .5 * (a + b) * dir[1]) / 1200) + air.clear, through = std::exp(-lost * (b - a));
    const double light = left * (1 - through) * (air.around + (1 - air.around) * lit(a, b));
    left *= through;
    return light;
}
// Slices with one step in each, and what the pixel mixes from two of them.
template <class Place, class Where, class Lit> static double stored(const Vec& eye, const Vec& dir, double far, int slices, int each, double bend, Place&& place, Where&& where, Lit&& lit) {
    const double s = std::min<double>(slices, slices * where(far));
    const int k = std::min(int(s), slices - 1);
    double light = 0, before = 0, left = 1;
    for (int q = 0; q < (k + 1) * each; ++q) {
        if (q == k * each) before = light;
        light += follow(eye, dir, place(double(q) / (slices * each)), place(double(q + 1) / (slices * each)), left, lit);
    }
    return before + (light - before) * (k ? s - k : std::pow(s, bend));
}
static double shown(double light) { return 255 * std::pow(std::clamp(light, 0., 1.), 1 / 2.2); }

int main() {
    int bad = 0;
    const auto check = [&](bool ok, const char* what) {
        if (!ok) printf("FAILED: %s\n", what), ++bad;
    };
    // The way there and back along a ray.
    constexpr double end = 1.2e6;
    double off = 0, back = 0;
    for (double t = 50; t < end; t *= 1.1) off = std::max(off, std::abs(glsl::airPlace(glsl::airWhere(float(t), float(end)), float(end)) / t - 1));
    for (const auto reach : {glsl::shaftReach(3000, 40000), glsl::shaftReach(90000, 40000)})
        for (int k = 0; k <= 100; ++k) back = std::max(back, std::abs(double(glsl::shaftWhere(reach, glsl::shaftPlace(reach, k / 100.f))) - k / 100.));
    check(off < 1e-3 && back < 1e-4, "places on a ray and on a line find their way back");
    // Hills on a stretch of a ray, against many places on it.
    double hills = 0;
    for (const float a : {-300.f, -30.f, -1.f, 0.f, 12.f, 400.f})
        for (const float b : {-500.f, -9.f, 0.f, .05f, 25.f, 900.f}) {
            double sum = 0;
            for (int k = 0; k < 20000; ++k) {
                const double s = std::clamp(.5 + .5 * (a + (b - a) * (k + .5) / 20000) / 13, 0., 1.);
                sum += s * s * (3 - 2 * s) / 20000;
            }
            hills = std::max(hills, std::abs(sum - glsl::meanAbove(a, b, 13)));
        }
    check(hills < 1e-3, "the part of a stretch that lies above the shadow of a hill");
    // A sheet as one step from light to shade against the exponential it stands for.
    double worst = 0;
    for (const float depth : {.01f, .3f, 1.f, 5.f, 40.f})
        for (double x = -8; x < 8; x += .1)
            worst = std::max(worst, std::abs(std::exp(-depth / (1 + std::exp(1.7 * x))) - (1 - glsl::sheetLost(glsl::sheetOf(depth, 0, 100), float(100 * x), float(100 * x)))));
    printf("The top of a sheet as one step: at most %.3f off\n", worst);
    check(worst < .07, "one step stands for the top of a sheet");
    // What the eight heights say of a straight fall from light to shade.
    double heights = 0, whole = 0;
    for (float from = -900; from < 19000; from += 130)
        for (const float size : {0.f, 200.f, 1500.f, -4000.f}) {
            const auto w = glsl::shadeWeights(from, from + size, 18900);
            const auto at = [](float h) { return (18900 - std::clamp(h, glsl::shadeLow.x, 18900.f)) / (18900 - glsl::shadeLow.x); };
            const auto fall = [&](const glsl::vec4& h) { return glsl::vec4(at(h.x), at(h.y), at(h.z), at(h.w)); };
            double mean = 0;
            for (int k = 0; k < 1000; ++k) mean += at(from + size * (k + .5f) / 1000) / 1000;
            heights = std::max(heights, std::abs(mean - glsl::dot(w.low, fall(glsl::shadeLow)) - glsl::dot(w.high, fall(glsl::shadeHigh))));
            if (std::max(from, from + size) < glsl::shadeHigh.w) whole = std::max(whole, std::abs(double(glsl::dot(w.low, glsl::vec4(1)) + glsl::dot(w.high, glsl::vec4(1))) - 1));
        }
    printf("Eight heights: %.5f off for a straight fall, %.5f for a full shade\n", heights, whole);
    check(heights < 1e-3 && whole < 1e-3, "the eight heights together give the mean of what lies between them");
    // One step shaded half by a low cloud and half by a high one. At a mean height
    // the shade would end at once, and the outline of a cloud show at each step.
    double both = 0, mean = 0;
    for (float h = -1000; h < 4000; h += 50) {
        const auto gone = [&](float middle, float at) { return 1 - std::exp(-30 / (1 + std::exp(1.7 * (at - middle) / 60))); };
        const auto of = [](const glsl::vec4& at, float middle) { return 1 - glsl::exp(-1 * glsl::depthOver(30, (at - glsl::vec4(middle)) / 60)); };
        const auto shade = [&](const glsl::vec4& at) { return .5f * of(at, 200) + .5f * of(at, 2600); };
        double truth = 0;
        for (int k = 0; k < 400; ++k) truth += .5 * (gone(200, h + 250 * (k + .5f) / 400) + gone(2600, h + 250 * (k + .5f) / 400)) / 400;
        const auto w = glsl::shadeWeights(h, h + 250, 18900);
        both += .01 * std::abs(truth - glsl::dot(w.low, shade(glsl::shadeLow)) - glsl::dot(w.high, shade(glsl::shadeHigh)));
        mean += .01 * std::abs(truth - glsl::sheetLost(.5f * glsl::sheetOf(30, 200, 60) + .5f * glsl::sheetOf(30, 2600, 60), h, h + 250));
    }
    printf("A low and a high cloud over one step: over 5 km of height the eight heights are %.3f off, one mean height %.3f\n", both, mean);
    check(both < .15 && mean > .2, "a step may have clouds at different heights");
    const auto over = glsl::shadeWeights(18900, 30000, 18900);
    check(glsl::dot(over.low, glsl::vec4(1)) + glsl::dot(over.high, glsl::vec4(1)) == 0, "no cloud shades what is above all clouds");

    // The light in one direction: from 2,000 points, from one point for each step
    // as it was, and from the sums.
    const auto many = [&](const Sky& sky, const Vec& eye, const Vec& dir, double far) {
        double light = 0, left = 1;
        for (int k = 0; k < 2000; ++k) {
            const auto place = [](double x) { return 90000 * x + (end - 90000) * std::pow(x, 12); };
            light += follow(eye, dir, std::min(far, place(k / 2000.)), std::min(far, place((k + 1) / 2000.)), left, [&](double a, double b) { return sky.light(along(eye, dir, .5 * (a + b))); });
        }
        return shown(light);
    };
    const auto points = [&](const Sky& sky, const Vec& eye, const Vec& dir, double far) {
        return shown(stored(eye, dir, far, 16, 4, 3, [](double x) { return end * x * x * x; }, [](double t) { return std::cbrt(t / end); },
                            [&](double a, double b) { return sky.light(along(eye, dir, .5 * (a + b))); }));
    };
    const auto summed = [&](const Lines& lines, const Vec& eye, const Vec& dir, double far) {
        return shown(stored(eye, dir, far, glsl::airSlices, 1, glsl::airBend, [](double x) { return double(glsl::airPlace(float(x), float(end))); },
                            [](double t) { return double(glsl::airWhere(float(t), float(end))); }, [&](double a, double b) {
                                if (b > 1.01 * glsl::airPlace(float(glsl::directSteps) / glsl::airSlices, float(end))) return lines.light(eye, dir, a, b);
                                double lit = 0;
                                for (int k = 0; k < glsl::directPoints; ++k) lit += lines.sky.light(along(eye, dir, a + (b - a) * (k + .5) / glsl::directPoints)) / glsl::directPoints;
                                return lit;
                            }));
    };
    // Sunset, seen from the ground. A shaft runs straight away from the sun, so on
    // the way out from the sun the error may drift but not go up and down. Where
    // it does, the outline of a cloud shows again. Haze throws light forward, so
    // there it outshines the clear air.
    {
        air = {6e-5, 1e-6, .05};
        const Sky sky(7 * M_PI / 180, true);
        const Vec eye{0, 250, 0}, side = unit(cross({0, 1, 0}, sky.sun)), up = cross(sky.sun, side);
        const Lines lines(sky, eye, -M_PI, 2 * M_PI);
        constexpr int cuts = 24, steps = 70;
        int echoes[2]{};
        double error[2]{};
        for (int cut = 0; cut < cuts; ++cut) {
            std::array<std::array<double, steps>, 2> off;
            for (int k = 0; k < steps; ++k) {
                const double roll = (cut + .5) / cuts * M_PI, away = (3 + .3 * k) * M_PI / 180;
                Vec dir;
                for (int c = 0; c < 3; ++c) dir[c] = std::cos(away) * sky.sun[c] + std::sin(away) * (std::cos(roll) * side[c] + std::sin(roll) * up[c]);
                const double truth = many(sky, eye, dir, end);
                off[0][k] = points(sky, eye, dir, end) - truth, off[1][k] = summed(lines, eye, dir, end) - truth;
            }
            for (int way = 0; way < 2; ++way) {
                // Turns of more than 1 of 255 against the last one.
                double low = off[way][0], high = low;
                int trend = 0;
                for (const double v : off[way]) {
                    error[way] = std::max(error[way], std::abs(v));
                    low = std::min(low, v), high = std::max(high, v);
                    if (trend >= 0 && v < high - 1) echoes[way] += trend, trend = -1, low = v;
                    else if (trend <= 0 && v > low + 1) echoes[way] -= trend, trend = 1, high = v;
                }
            }
        }
        const char* names[] = {"a point for each step:", "running sums:"};
        for (int way = 0; way < 2; ++way) printf("Sunset, %-22s %3d false turns on %d ways out from the sun, error at most %.1f of 255\n", names[way], echoes[way], cuts, error[way]);
        check(echoes[0] > 20, "the outline of a cloud shows again and again with one point for each step, so this test can see it");
        check(echoes[1] < 7, "the outline of a cloud shows once");
        air = {};
    }
    for (const double elevation : {31., 15.}) {
        const Sky sky(elevation * M_PI / 180, false);
        constexpr int flights = 6, blocks = 96, rows = 5;
        // Up and down in degrees, and where something ends the ray.
        const double lifts[rows] = {-2, 1, 3, 6, 3}, ends[rows] = {0, 0, 0, 0, 20000};
        enum { Reference, Points, Sums, ways };
        std::vector<double> seen(size_t(ways) * rows * flights * blocks);
        const auto at = [&](int way, int row, int flight, int block) -> double& { return seen[size_t((way * rows + row) * flights + flight) * blocks + block]; };
        for (int flight = 0; flight < flights; ++flight) {
            const Vec eye{0, 700, -4000. + 100 * flight};
            // The view goes 35 degrees beside the sun.
            const auto look = [&](double x, double lift) { const double a = 35 * M_PI / 180 + x; return unit({std::sin(a), std::tan(lift * M_PI / 180), std::cos(a)}); };
            double low = 1e9, high = -1e9;
            for (const double x : {-.6, .6}) for (const double lift : {-2., 6.}) {
                const Vec d = look(x, lift);
                const double a = std::atan2(dot(d, sky.v), dot(d, sky.u)), mid = std::atan2(dot(look(0, 2), sky.v), dot(look(0, 2), sky.u));
                const double turn = std::remainder(a - mid, 2 * M_PI);
                low = std::min(low, mid + turn), high = std::max(high, mid + turn);
            }
            const Lines lines(sky, eye, low - .01, high - low + .02);
            for (int row = 0; row < rows; ++row)
                for (int block = 0; block < blocks; ++block) {
                    const Vec dir = look(((block + .5) / blocks - .5) * 1.1, lifts[row]);
                    const double far = lifts[row] < 0 ? 700 / -dir[1] : ends[row] > 0 ? ends[row] : end;
                    at(Reference, row, flight, block) = many(sky, eye, dir, far);
                    at(Points, row, flight, block) = points(sky, eye, dir, far);
                    at(Sums, row, flight, block) = summed(lines, eye, dir, far);
                }
        }
        for (const int way : {Points, Sums}) {
            std::vector<double> error, change;
            for (int row = 0; row < rows; ++row)
                for (int flight = 0; flight < flights; ++flight)
                    for (int block = 0; block < blocks; ++block) {
                        const double e = at(way, row, flight, block) - at(Reference, row, flight, block);
                        error.push_back(std::abs(e));
                        if (flight) change.push_back(std::abs(e - at(way, row, flight - 1, block) + at(Reference, row, flight - 1, block)));
                    }
            std::sort(error.begin(), error.end()), std::sort(change.begin(), change.end());
            const double e = error[error.size() * 99 / 100], c = change[change.size() * 99 / 100];
            printf("Sun at %.0f degrees, %-22s error %.1f of 255 (at most %.1f), and it changes by %.1f in 100 m (%.1f)\n", elevation, way == Points ? "a point for each step:" : "running sums:", e, error.back(), c, change.back());
            if (way == Sums) check(e < 3 && c < 1, "shafts are where a long sum has them, and stay there while the eye moves");
            else check(e > 3 && c > 1, "one point for each step shows puffs, so this test can see them");
        }
    }
    return bad != 0;
}

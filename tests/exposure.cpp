// The exposure on the way up and down. Whatever the light of a view, no height
// may make the picture jump, and below and above the band the rules are plain.
// Where lamps shine at night, the exposure opens up to 4,000 times near the
// ground, so it has further to go in the same band.
#include <algorithm>
#include <cmath>
#include <cstdio>

// What the shader has built in.
static float min(float a, float b) { return std::min(a, b); }
static float max(float a, float b) { return std::max(a, b); }
static float clamp(float x, float a, float b) { return std::clamp(x, a, b); }
static float mix(float a, float b, float x) { return a + (b - a) * x; }
static float exp(float x) { return std::exp(x); }
static float log(float x) { return std::log(x); }
static float pow(float x, float y) { return std::pow(x, y); }
#include "../shaders/includes/exposure.glsl"

// Of 255, for a surface that shows as middle gray or brighter.
static double step(double a, double b) { return 255 * std::abs(1 - std::pow(std::min(a, b) / std::max(a, b), 1 / 2.2)); }

int main() {
    int bad = 0;
    const auto check = [&](bool ok, const char* what) {
        if (!ok) printf("FAILED: %s\n", what), ++bad;
    };
    bool same = true;
    for (const bool lamps : {false, true}) {
        const float open = lamps ? 4000 : 7; // how far it opens at most
        const double least = lamps ? 1e-7 : .001; // the darkest that adaptEye() counts
        double most = 0, where = 0, light = 0;
        for (double all = least; all < 10.5; all *= std::pow(10., 1 / 15.)) { // up to 10 times the brightest white of an ordinary day
            for (const float bright : {max(float(all), .03f), max(2 * float(all), .1f), .1f}) {
                float before = exposureWanted(0, float(all), bright, open);
                for (int h = 20; h <= 40000; h += 20) {
                    const float now = exposureWanted(float(h), float(all), bright, open);
                    if (step(now, before) > most) most = step(now, before), where = h, light = all;
                    before = now;
                }
                for (const float h : {0.f, 5000.f, 10000.f}) same &= std::abs(exposureWanted(h, float(all), bright, open) / exposureFor(float(all), .35f, open) - 1) < 1e-5f;
                for (const float h : {20000.f, 30000.f, 1e8f}) same &= std::abs(exposureWanted(h, float(all), bright, open) / exposureFor(bright, .13f, open) - 1) < 1e-5f;
            }
        }
        printf("%s lamps, 20 m of height change the picture by %.2f of 255 at most, at %.0f m with a light of %.2g\n", lamps ? "With" : "Without", most, where, light);
        check(most < (lamps ? 3 : 1), lamps ? "no height makes the picture jump where lamps shine" : "no height makes the picture jump");
    }
    check(same, "the rule for the ground holds up to 10 km, and the one for great heights from 20 km on");
    // The light of two views at 15 km on 25 December 2026, and the night.
    const auto near = [](float a, double b) { return std::abs(a - b) < .001; };
    check(near(exposureWanted(5000, .221f, .221f, 7), 1), "ordinary daylight stays as it is near the ground");
    check(near(exposureWanted(30000, .221f, .221f, 7), .672), "broken clouds from high up");
    check(near(exposureWanted(5000, 1.11f, 1.11f, 7), .421) && near(exposureWanted(30000, 1.11f, 1.11f, 7), .200), "a storm in the sun");
    check(near(exposureWanted(100, .001f, .1f, 7), 7) && near(exposureWanted(1e6f, .001f, .1f, 7), 1), "it opens in the night, but not for the dark of space");
    return bad != 0;
}

// The exposure on the way up and down. Whatever the light of a view, no height
// may make the picture jump, and below and above the band the rules are plain.
// At night, and where lamps shine, the exposure opens up to 4,000 times near
// the ground, so it has further to go in the same band.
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
    check(exposureRim(4000,0,8,10,.05f) < 21 && exposureRim(4000,0,8,10,.05f) > 19,
          "a bright resolved crescent protects the image when the sparse grid misses it");
    check(exposureRim(4000,0,8,10,0) == 4000 && exposureRim(4000,0,1,10,.1f) == 4000 &&
          exposureRim(4000,0,8,1,.1f) == 4000 && exposureRim(4000,exposureLit,8,10,.1f) == 4000 &&
          exposureRim(1,0,8,10,1) == 1, "leave darkness, small discs, low flight and daylight alone");
    // A moving limb can switch the meter between almost empty space and
    // bright sky. Sweep the cutoff and test a worst case at three rates.
    check(exposureWeight(.019f) == 0 && exposureWeight(.041f) == 1 &&
          exposureWeight(.0301f)-exposureWeight(.0299f) < .02f, "soft limb threshold");
    for (int rate : {30,60,144}) {
        float opening = 1, closing = 16, steady = 1;
        float worst = 0;
        for (int i=0; i<rate; ++i) {
            opening = exposureStep(opening, exposureNight, 1.f/rate);
            closing = exposureStep(closing, .02f, 1.f/rate);
            float wanted = exposureWanted(1.e6f, 1.e-7f, .3f, (i%2 ? 11.f : 12.f)/576.f, exposureNight, 1.f);
            float next = exposureStep(steady,wanted,1.f/rate);
            worst = std::max(worst,std::abs(std::log2(next/steady)));
            steady = next;
        }
        printf("%d Hz, after 1 s opened %.3f stops, closed %.3f, limb step at most %.4f stops\n",
               rate, std::log2(opening), std::log2(16/closing), worst);
        check(std::abs(opening-4) < .001f && std::abs(closing-1) < .001f, "frame-rate independent stop limits");
        check(worst <= 4.001f/rate, "no flash from a single sample");
    }
    check(exposureStep(1,1.01f,.016f)==1 && exposureStep(1,exposureNight,5.f)<1.08f,
          "ignore small fluctuations and bound a long frame");
    bool same = true;
    // Whether lamps shine, and how much of the night there is.
    const struct { const char* name; bool lamps; float night; } cases[] = {{"By day", false, 0}, {"At dusk", false, .5f}, {"At night", false, 1}, {"With lamps by day", true, 0}, {"With lamps at night", true, 1}};
    for (const auto& c : cases) {
        const float open = c.lamps ? exposureNight : exposureMost(c.night); // how far it opens at most
        const double least = c.lamps ? 1e-7 : exposureLeast(c.night);       // the darkest that adaptEye() counts
        double most = 0, where = 0, light = 0;
        for (double all = least; all < 10.5; all *= std::pow(10., 1 / 15.)) // up to 10 times the brightest white of an ordinary day
            for (const float bright : {max(float(all), .03f), max(2 * float(all), .1f), .1f})
                for (const float lit : {0.f, .01f, .03f, .04f, 1.f}) {
                    float before = exposureWanted(0, float(all), bright, lit, open, c.night);
                    for (int h = 20; h <= 40000; h += 20) {
                        const float now = exposureWanted(float(h), float(all), bright, lit, open, c.night);
                        if (step(now, before) > most) most = step(now, before), where = h, light = all;
                        before = now;
                    }
                    for (const float h : {0.f, 5000.f, 10000.f}) same &= std::abs(exposureWanted(h, float(all), bright, lit, open, c.night) / exposureFor(float(all), .35f, open) - 1) < 1e-5f;
                    if (c.night == 0 || lit >= .04f)
                        for (const float h : {20000.f, 30000.f, 1e8f}) same &= std::abs(exposureWanted(h, float(all), bright, lit, open, c.night) / exposureFor(bright, .13f, open) - 1) < 1e-5f;
                }
        printf("%s, 20 m of height change the picture by %.2f of 255 at most, at %.0f m with a light of %.2g\n", c.name, most, where, light);
        check(most < (open > 7 ? 3 : 1), "no height makes the picture jump");
    }
    check(same, "the rule for the ground holds up to 10 km, and the one for great heights from 20 km on");

    // The night comes evenly in stops while the sun sinks by 6 degrees, and by day nothing is different.
    const auto close = [](float a, double b) { return std::abs(a / b - 1) < 1e-4; };
    check(nightAt(-90, 0) == 0 && nightAt(0, 0) == 0 && nightAt(-.01f, 50000) == 0 && exposureMost(0) == 7 && exposureLeast(0) == .001f, "with the sun up it is day, also high in the air");
    check(nightAt(6, 0) == 1 && nightAt(90, 0) == 1 && close(exposureMost(1), 4000) && close(exposureLeast(1), 1e-7), "6 degrees below the horizon it is night");
    for (float sunk = 0; sunk < 6; sunk += .25f) check(std::abs(std::log2(exposureMost(nightAt(sunk + .25f, 0)) / exposureMost(nightAt(sunk, 0))) - std::log2(4000 / 7.) / 24) < 1e-3, "each part of a degree opens it as far");
    // Out of the air the sun stands above the horizon, and still the sky is black.
    check(nightAt(-30, 1e5f) == 1 && nightAt(-30, 1e8f) == 1, "out of the air the picture tells");
    check(close(exposureWanted(1e6f, 1e-7f, .1f, 0, exposureMost(1), 1), 4000), "it opens for nothing but stars");
    // A disc 74 pixels across in a 600-pixel-high frame only reaches a
    // handful of samples on the 32 by 18 grid. Its brightness should set
    // the exposure while it grows, without relying on a catalogue target.
    {
        constexpr float sparse = .002f, light = .026f;
        const auto meter = [](float lit) {
            return exposureWanted(5.e6f,1.e-7f,light,lit,exposureNight,1.f);
        };
        const auto disc = [](float radius, float chord, float incident) {
            return exposureSubject(sparse,radius*18,2*radius,chord,incident);
        };
        const float target = exposureFor(light,.13f,exposureNight);
        check(meter(sparse) > 1000 && close(meter(disc(37.f/600,.92f,.05f)),target),
              "a centred, resolved disc retains surface detail in space");
        check(disc(0,.92f,.05f) == sparse && disc(.02f,.92f,.05f) == sparse &&
              disc(.06f,0,.05f) == sparse && disc(.06f,.92f,0) == sparse && disc(1,.92f,.05f) == sparse,
              "stars, off-axis, dark and full-frame subjects retain the ordinary meter");
        check(exposureSubject(.1f,2,.2f,1,.5f) == .1f, "well-lit frames keep their coverage");
        // Through the limits of resolution, centring and direct light, the
        // target must change continuously even before temporal adaptation.
        for (int edge=0; edge<4; ++edge) {
            float previous = 0;
            for (int i=0; i<=1000; ++i) {
                const float t = i/1000.f;
                const float radius = edge == 0 ? (1+t)/36.f : edge == 3 ? 1.f-.5f*t : .06f;
                const float now = meter(disc(radius,edge == 1 ? .5f*t : 1.f,edge == 2 ? .02f*t : .1f));
                if (i) check(now <= previous*1.00001f && std::log2(previous/now) < .03f,
                             "the acquired disc closes the iris smoothly");
                if (i == 0) check(close(now,meter(sparse)), "begin at ordinary exposure");
                if (i == 1000) check(close(now,target), "end at subject exposure");
                previous = now;
            }
        }
    }
    // Pitching by 0.35 degrees around a sunlit limb can bring another
    // partial row of the grid into view. The camera's centre is black.
    // Keep metering the planet through the row change, even though its
    // weighted share alone would call for a night exposure.
    {
        const float wide = 4.f/3.f, circle = 3.14159265f/16.f;
        const auto meter = [](float weighted, float area) {
            return exposureWanted(5e6f, 1e-7f, .30f, exposureCoverage(weighted,area), exposureMost(1), 1);
        };
        for (int count = 58; count <= 72; ++count) {
            float area = count/576.f, weighted = area*.25f*wide/(wide-circle);
            check(weighted < .04f && close(meter(weighted,area), exposureFor(.30f,.13f,7)),
                  "an off-centre limb stays on the daylight meter");
        }
        check(close(meter(.05f,.01f),exposureFor(.30f,.13f,7)), "a small centred subject still counts");
        check(close(meter(0,0),4000), "an empty field still opens for stars");
    }
    check(close(exposureWanted(1e6f, 1e-3f, .3f, .04f, exposureMost(1), 1), exposureFor(.3f, .13f, 7)), "a planet in the sun closes it as before");
    // A crescent that grows in the view: no place more that is lit makes a switch of it.
    {
        double largest = 0;
        for (int k = 0; k < 30; ++k) {
            const auto at = [](int n) { return exposureWanted(1e6f, std::exp((1 - n / 576.f) * std::log(1e-7f) + n / 576.f * std::log(.3f)), n ? .3f : .1f, n / 576.f, exposureMost(1), 1); };
            check(at(k + 1) <= at(k) * 1.0001f, "more light never opens it");
            largest = std::max(largest, std::log2(double(at(k)) / at(k + 1)));
        }
        printf("One lit place more of 576 closes the exposure by %.2f stops at most\n", largest);
        check(largest < 1, "a growing crescent closes it softly");
    }
    // The light of two views at 15 km on 25 December 2026, and the night.
    const auto near = [](float a, double b) { return std::abs(a - b) < .001; };
    check(near(exposureWanted(5000, .221f, .221f, 1, 7, 0), 1), "ordinary daylight stays as it is near the ground");
    check(near(exposureWanted(30000, .221f, .221f, 1, 7, 0), .672), "broken clouds from high up");
    check(near(exposureWanted(5000, 1.11f, 1.11f, 1, 7, 0), .421) && near(exposureWanted(30000, 1.11f, 1.11f, 1, 7, 0), .200), "a storm in the sun");
    check(near(exposureWanted(100, .001f, .1f, 1, 7, 0), 7) && near(exposureWanted(30000, .001f, .1f, 0, 7, 0), 1), "it opens below dark trees, but not for the dark sky of the day high up");
    return bad != 0;
}

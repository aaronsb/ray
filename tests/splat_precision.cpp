// How exactly thin layers of splats blend from far to near: in the whole numbers
// of today, in the half floats of before, and against exact numbers.
#include "../shaders/includes/splat_range.glsl"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <random>
#include <vector>
#include <qfloat16.h>

namespace {
struct Layer { float color, alpha; };
struct Pixel { double color = 0, alpha = 0; };

// Cards may round half floats to the nearest or toward zero.
double half(double x, bool towardZero) {
    qfloat16 h = qfloat16(float(x));
    if (towardZero && double(float(h)) > x) { // nothing here is below 0
        uint16_t bits;
        std::memcpy(&bits, &h, 2);
        --bits;
        std::memcpy(&h, &bits, 2);
    }
    return float(h);
}
double whole(double x) { return std::round(std::clamp(x, 0., 1.) * 65535) / 65535; }

// The nearest layer comes last, as the sorted list draws them.
template <class Round> Pixel blend(const std::vector<Layer>& layers, double range, Round round) {
    Pixel p;
    for (const auto& l : layers) {
        const double a = round(l.alpha);
        p.color = round(round(l.color / range) * a + p.color * (1 - a));
        p.alpha = round(a + p.alpha * (1 - a));
    }
    p.color *= range;
    return p;
}
} // namespace

int main() {
    int bad = 0;
    const auto check = [&](bool ok, const char* kind, const char* what, double found) {
        if (!ok) printf("wrong: %s, %s, %.4f\n", kind, what, found), ++bad;
    };
    std::mt19937 random(5);
    const auto between = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(random); };
    // As a footprint gives them.
    const auto mixed = [&](float peak) { return [&, peak] { return std::min(.99f, between(.02f, peak) * std::exp(-.5f * between(0, 11))); }; };
    const auto even = [](float a) { return [a] { return a; }; };
    struct Kind {
        const char* name;
        int count;
        std::function<float()> alpha;
    };
    const Kind kinds[] = {{"thin air", 60, mixed(.05f)},        {"forest", 80, mixed(.9f)},         {"storm", 225, mixed(.4f)},
                          {"even .01 x 100", 100, even(.01f)},  {"even .01 x 400", 400, even(.01f)}, {"even .02 x 400", 400, even(.02f)},
                          {"even .04 x 225", 225, even(.04f)},  {"even .04 x 400", 400, even(.04f)}, {"even 1/255 x 1024", 1024, even(1 / 255.f)}};
    double stalled = 0;
    printf("worst error, of 255    half floats, nearest    toward zero    whole numbers\n");
    for (const auto& kind : kinds) {
        double nearest = 0, zero = 0, now = 0;
        for (int k = 0; k < 1500; ++k) {
            std::vector<Layer> layers;
            const float base = between(.2f, .9f), behind = between(0, 1);
            for (int i = 0; i < kind.count; ++i)
                // splat_color.frag drops what is thinner than a step of 255.
                if (const float a = kind.alpha(); a >= 1 / 255.f) layers.push_back({std::clamp(base + between(-.15f, .15f), 0.f, 1.f), a});
            const auto shown = [&](const Pixel& p) { return 255 * (p.color + (1 - p.alpha) * behind); };
            const auto exact = blend(layers, 1, [](double x) { return x; });
            const auto off = [&](const Pixel& p) { return std::abs(shown(p) - shown(exact)); };
            nearest = std::max(nearest, off(blend(layers, 1, [](double x) { return half(x, false); })));
            zero = std::max(zero, off(blend(layers, 1, [](double x) { return half(x, true); })));
            const auto today = blend(layers, colorRange, whole);
            now = std::max(now, off(today));
            stalled = std::max(stalled, exact.alpha - today.alpha);
        }
        printf("%-18s %23.2f %14.2f %16.2f\n", kind.name, nearest, zero, now);
        check(now < 1, kind.name, "the picture is right to a step of 255", now);
        if (kind.name[0] == 'e' && kind.count >= 225) check(now < .5 * nearest, kind.name, "better than half floats", now);
    }
    // 225 layers of .04 stopped at an alpha of .9941 in half floats instead of .9999.
    check(stalled < .001, "all", "alpha reaches what the layers give", stalled);
    // A capture can hold colors above 1, which must not end there.
    const double bright = blend({{3.5f, .8f}}, colorRange, whole).color;
    check(std::abs(bright - 2.8) < 1e-3, "bright", "colors above 1 stay", bright);
    return bad != 0;
}

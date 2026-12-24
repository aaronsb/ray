// How exactly thin layers of splats blend from far to near in half floats, with
// the random share of splat_share.glsl and without it, against exact numbers.
using uint = unsigned;
#include "../shaders/includes/splat_share.glsl"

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
struct Layer { float color, alpha, x, y; }; // x and y: where in the splat, as splat_color.frag sees it
struct Pixel { double color = 0, passes = 1; };

template <class To, class From> To bits(From from) {
    static_assert(sizeof(To) == sizeof(From));
    To to;
    std::memcpy(&to, &from, sizeof to);
    return to;
}

// Cards may round half floats to the nearest or toward zero.
double half(double x, bool towardZero) {
    qfloat16 h = qfloat16(float(x));
    if (towardZero && double(float(h)) > x) h = bits<qfloat16>(uint16_t(bits<uint16_t>(h) - 1)); // nothing here is below 0
    return float(h);
}

// The nearest layer comes last, as the sorted list draws them.
Pixel exact(const std::vector<Layer>& layers) {
    Pixel p;
    for (const auto& l : layers) p.color = l.color * l.alpha + p.color * (1 - l.alpha), p.passes *= 1 - l.alpha;
    return p;
}
Pixel before(const std::vector<Layer>& layers, bool zero) {
    double color = 0, alpha = 0;
    for (const auto& l : layers) {
        const double a = half(l.alpha, zero);
        color = half(half(l.color, zero) * a + color * (1 - a), zero), alpha = half(a + alpha * (1 - a), zero);
    }
    return {color, 1 - alpha};
}
Pixel now(const std::vector<Layer>& layers, bool zero, bool share) {
    Pixel p;
    for (const auto& l : layers) {
        const double a = half(share ? l.alpha - splatShare(bits<uint>(l.x), bits<uint>(l.y)) : l.alpha, zero);
        p.color = half(half(l.alpha * l.color, zero) + p.color * (1 - a), zero), p.passes = half(p.passes * (1 - a), zero);
    }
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
        float light = 1;
    };
    const Kind kinds[] = {{"thin air", 60, mixed(.05f)},        {"forest", 80, mixed(.9f)},          {"storm", 225, mixed(.4f)},
                          {"storm at night", 225, mixed(.4f), .03f}, {"even .01 x 100", 100, even(.01f)}, {"even .01 x 400", 400, even(.01f)},
                          {"even .02 x 400", 400, even(.02f)},  {"even .04 x 225", 225, even(.04f)}, {"even .04 x 400", 400, even(.04f)},
                          {"even 1/255 x 1024", 1024, even(1 / 255.f)}};
    for (const bool zero : {true, false}) {
        double open[2]{};
        printf("half floats rounded %s\n%-28s %24s %34s %10s\n", zero ? "toward zero" : "to the nearest", "of 255: worst, spread, mean", "before", "now", "not asked");
        for (const auto& kind : kinds) {
            double worst[3]{}, mean[3]{}, spread[3]{};
            constexpr int pixels = 1500;
            for (int k = 0; k < pixels; ++k) {
                std::vector<Layer> layers;
                const float base = between(.2f, .9f), behind = kind.light * between(0, 1);
                for (int i = 0; i < kind.count; ++i)
                    // splat_color.frag drops what is thinner than a step of 255.
                    if (const float a = kind.alpha(); a >= 1 / 255.f)
                        layers.push_back({kind.light * std::clamp(base + between(-.15f, .15f), 0.f, 1.f), a, between(-3, 3), between(-3, 3)});
                const auto shown = [&](const Pixel& p) { return 255 * (p.color + p.passes * behind); };
                const auto right = exact(layers);
                const Pixel ways[] = {before(layers, zero), now(layers, zero, zero), now(layers, zero, !zero)};
                for (int i = 0; i < 3; ++i) {
                    const double off = shown(ways[i]) - shown(right);
                    worst[i] = std::max(worst[i], std::abs(off)), mean[i] += off / pixels, spread[i] += off * off / pixels;
                }
                for (int i = 0; i < 2; ++i) open[i] = std::max(open[i], ways[i].passes - right.passes);
            }
            for (auto& s : spread) s = std::sqrt(s);
            printf("%-28s %10.2f %6.2f %+6.2f %20.2f %6.2f %+6.2f %10.2f\n", kind.name, worst[0], spread[0], mean[0], worst[1], spread[1], mean[1], spread[2]);
            check(std::abs(mean[1]) < .15 + .02 * spread[2], kind.name, "nothing gets darker or brighter as a whole", mean[1]);
            // Off by a third of a step at random, a pixel looks as it should.
            check(spread[1] < std::max(.35, .5 * spread[0]), kind.name, "closer than before", spread[1]);
            // The share for one kind of card is wrong on the other.
            if (kind.count == 400) check(spread[2] > 2 * spread[1], kind.name, "it matters how the card rounds", spread[2]);
        }
        // 225 layers of .04 stopped at an alpha of .988 where cards round toward zero.
        check(open[1] < .5 * open[0], "all", "alpha reaches what the layers give", open[1]);
        printf("most that still passes and should not: %.4f before, %.4f now\n", open[0], open[1]);
    }
    return bad != 0;
}

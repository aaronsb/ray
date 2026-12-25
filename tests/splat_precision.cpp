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

// Cards may round half floats to the nearest or toward zero, and some round the
// factor 1-alpha as well before they multiply.
struct Card { bool zero, roundsFactor; };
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
Pixel before(const std::vector<Layer>& layers, Card card) {
    const bool zero = card.zero;
    double color = 0, alpha = 0;
    for (const auto& l : layers) {
        const double a = half(l.alpha, zero);
        const double left = card.roundsFactor ? half(1 - a, zero) : 1 - a;
        color = half(half(l.color, zero) * a + color * left, zero), alpha = half(a + alpha * left, zero);
    }
    return {color, 1 - alpha};
}
// towardZero is what Ray takes the card for.
Pixel now(const std::vector<Layer>& layers, Card card, bool towardZero) {
    const bool zero = card.zero;
    Pixel p;
    for (const auto& l : layers) {
        const double a = half(l.alpha - splatShare(bits<uint>(l.x), bits<uint>(l.y), towardZero), zero), left = card.roundsFactor ? half(1 - a, zero) : 1 - a;
        p.color = half(half(l.alpha * l.color, zero) + p.color * left, zero), p.passes = half(p.passes * left, zero);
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
    for (const Card card : {Card{true, false}, Card{false, false}, Card{false, true}}) {
        const bool zero = card.zero;
        double open[2]{};
        printf("half floats rounded %s%s\n%-28s %24s %34s %10s\n", zero ? "toward zero" : "to the nearest", card.roundsFactor ? ", the factor too" : "", "of 255: worst, spread, mean", "before", "now", "wrong share");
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
                const Pixel ways[] = {before(layers, card), now(layers, card, zero), now(layers, card, !zero)};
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
        // Colors that differ hide what layers that are all alike get wrong: 400 of
        // .01 with a constant share come out 1.7 of 255 too dark, and without any 2.4
        // too bright where the factor is rounded.
        {
            constexpr int pixels = 4000;
            double mean = 0;
            for (int k = 0; k < pixels; ++k) {
                std::vector<Layer> layers;
                for (int i = 0; i < 400; ++i) layers.push_back({.8f, .01f, between(-3, 3), between(-3, 3)});
                mean += 255 * (now(layers, card, zero).color - exact(layers).color) / pixels;
            }
            printf("400 layers of .01, all of color .8: %+.2f\n", mean);
            check(std::abs(mean) < .7, "alike", "layers that are all alike come out right on average", mean);
        }
        // 225 layers of .04 stopped at an alpha of .988 where cards round toward zero.
        check(open[1] < .5 * open[0], "all", "alpha reaches what the layers give", open[1]);
        printf("most that still passes and should not: %.4f before, %.4f now\n", open[0], open[1]);
    }
    // The shares of a pixel and its neighbors, in splats of many sizes.
    double sum = 0, square = 0, beside = 0, below = 0;
    constexpr int pairs = 200000;
    for (int k = 0; k < pairs; ++k) {
        const float width = std::pow(10.f, between(0, 4)), x = between(-3, 3), y = between(-3, 3);
        const auto share = [](float x, float y) { return splatRandom(bits<uint>(x), bits<uint>(y)); };
        const double a = share(x, y) - .5;
        sum += a, square += a * a, beside += a * (share(x + 1 / width, y) - .5), below += a * (share(x, y + 1 / width) - .5);
    }
    printf("shares: mean %.3f, square %.4f of .0833, like the pixel beside %.3f and below %.3f\n", .5 + sum / pairs, square / pairs, 12 * beside / pairs, 12 * below / pairs);
    check(std::abs(sum / pairs) < .01 && std::abs(square / pairs - 1 / 12.) < .002, "shares", "they are even between 0 and 1", square / pairs);
    check(std::abs(12 * beside / pairs) < .03 && std::abs(12 * below / pairs) < .03, "shares", "neighbors have nothing in common", 12 * std::max(std::abs(beside), std::abs(below)) / pairs);
    return bad != 0;
}

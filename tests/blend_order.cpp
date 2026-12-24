// Splats blended from near to far, with closed pixels left out, against exact
// numbers and against the single draw from far to near.
using uint = unsigned;
double min(double a, double b) { return a < b ? a : b; }
double max(double a, double b) { return a > b ? a : b; }
double clamp(double x, double a, double b) { return min(max(x, a), b); }
#include <cmath>
using std::log;
#include "../shaders/includes/closed.glsl"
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
struct Layer {
    float color, alpha, depth;
    bool soft; // clouds and sky, which leave no depth
    float x, y; // where in the splat, as splat_color.frag sees it
};
// What passes the splats, and what passes those that leave a depth.
struct Pixel {
    double color = 0, passes = 1, depth = 0, open = 1;
    int shaded = 0;
};
template <class To, class From> To bits(From from) {
    static_assert(sizeof(To) == sizeof(From));
    To to;
    std::memcpy(&to, &from, sizeof to);
    return to;
}
// Cards may round half floats to the nearest or toward zero.
bool towardZero = false;
double half(double x) {
    qfloat16 h = qfloat16(float(x));
    if (towardZero && double(float(h)) > x) h = bits<qfloat16>(uint16_t(bits<uint16_t>(h) - 1)); // nothing here is below 0
    return float(h);
}
double covers(const Layer& l) { return half(towardZero ? l.alpha - splatShare(bits<uint>(l.x), bits<uint>(l.y)) : l.alpha); }

Pixel exact(const std::vector<Layer>& layers) {
    Pixel p;
    for (const auto& l : layers) {
        const double a = l.alpha, d = l.soft ? 0 : a;
        p.color += p.passes * a * l.color, p.passes *= 1 - a;
        p.depth += p.open * d * l.depth, p.open *= 1 - d;
    }
    return p;
}

// shares is false for the way without splat_share.glsl.
Pixel farToNear(const std::vector<Layer>& layers, bool shares = true) {
    Pixel p;
    for (auto l = layers.rbegin(); l != layers.rend(); ++l) {
        const double a = shares ? covers(*l) : half(l->alpha), d = l->soft ? 0 : a;
        p.color = half(half(l->alpha * l->color) + p.color * (1 - a)), p.passes = half(p.passes * (1 - a));
        p.depth = half(l->soft ? p.depth : half(l->alpha * l->depth) + p.depth * (1 - d)), p.open = half(p.open * (1 - d));
        ++p.shaded;
    }
    return p;
}

// early plants a fault: a mark that already counts the batch to come.
Pixel nearToFar(const std::vector<Layer>& layers, size_t batches, bool early = false) {
    double counted = 0;
    Pixel p;
    double mark = 1, passes = 1, open = 1;
    for (size_t k = 0; k < batches; ++k) {
        const size_t from = layers.size() * k / batches, to = layers.size() * (k + 1) / batches;
        if (early)
            for (size_t i = from; i < to; ++i) passes *= 1 - layers[i].alpha, open *= 1 - (layers[i].soft ? 0 : layers[i].alpha);
        else passes = p.passes, open = p.open;
        if (k && passes <= openAt) mark = std::min<double>(mark, open > openAt ? opaqueMark : closedMark);
        for (size_t i = from; i < to; ++i) {
            const auto& l = layers[i];
            if (!((l.soft ? skipSoft : skipAll) < mark)) continue;
            const double a = covers(l), d = l.soft ? 0 : a;
            p.color = half(p.passes * half(l.alpha * l.color) + p.color), p.passes = half(p.passes * (1 - a));
            p.depth = half(p.open * (l.soft ? 0 : half(l.alpha * l.depth)) + p.depth), counted = half(counted + p.open), p.open = half(p.open * (1 - d));
            ++p.shaded;
        }
    }
    if (towardZero) { // as splat_resolve.comp does
        const float layers = layersDrawn(counted, p.passes, p.open);
        p.color *= 1 + lostEach * layers;
        p.depth *= 1 + lostEach * layers * min(1, max(1e-6, p.passes) / max(1e-6, p.open));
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
    // As a footprint gives them, cut off at a step of 255.
    const auto mixed = [&](float peak) { return [&, peak] { return std::min(.99f, between(.02f, peak) * std::exp(-.5f * between(0, 11))); }; };
    const auto even = [](float a) { return [a] { return a; }; };
    struct Kind {
        const char* name;
        int count;
        std::function<float()> alpha;
        float clouds; // share of them. Below 0 they all stand in front of the land
        float light = 1;
    };
    const Kind kinds[] = {{"thin air", 60, mixed(.05f), .5f},         {"forest", 80, mixed(.9f), .05f},         {"storm", 225, mixed(.4f), 1},
                          {"land behind", 200, mixed(.6f), -.7f},     {"even .01 x 100", 100, even(.01f), 1},   {"even .01 x 400", 400, even(.01f), 1},
                          {"even .02 x 225", 225, even(.02f), 1},     {"even .02 x 400", 400, even(.02f), 1},   {"even .04 x 100", 100, even(.04f), 1},
                          {"even .04 x 225", 225, even(.04f), 1},     {"even .04 x 400", 400, even(.04f), 1},   {"even land", 400, even(.04f), 0},
                          {"even 1/255 x 1024", 1024, even(1 / 255.f), 1},     {"storm at night", 225, mixed(.4f), 1, .03f}};
    double faulty = 0;
    for (const bool zero : {false, true}) {
        towardZero = zero;
        printf("half floats rounded %s\n%-18s %38s %20s %34s %12s\n", zero ? "toward zero" : "to the nearest", "of 255: worst, spread, mean", "far to near, one draw", "without shares", "near to far, 1 to 16 batches", "layers");
        for (const auto& kind : kinds) {
            constexpr int pixels = 1500;
            double worst[2]{}, spread[2]{}, mean[2]{}, plain = 0, hides = 0, deepest = 0, all = 0, shaded = 0;
            for (int k = 0; k < pixels; ++k) {
                std::vector<Layer> layers;
                const float base = between(.2f, .9f), behind = kind.light * between(0, 1);
                for (int i = 0; i < kind.count; ++i) {
                    const float a = kind.alpha();
                    const bool soft = kind.clouds < 0 ? i < -kind.clouds * kind.count : between(0, 1) < kind.clouds;
                    const float color = kind.light * std::clamp(base + between(-.15f, .15f), 0.f, 1.f), x = between(-3, 3), y = between(-3, 3);
                    if (a >= 1 / 255.f) layers.push_back({color, a, .5f + .02f * i, soft, x, y});
                }
                const auto shown = [&](const Pixel& p) { return 255 * (p.color + p.passes * behind); };
                const auto right = exact(layers);
                const auto note = [&](int way, const Pixel& p, double share) {
                    const double off = shown(p) - shown(right);
                    worst[way] = std::max(worst[way], std::abs(off)), spread[way] += share * off * off, mean[way] += share * off;
                };
                note(0, farToNear(layers), 1. / pixels);
                const double off = shown(farToNear(layers, false)) - shown(right);
                plain += off * off / pixels;
                const auto one = nearToFar(layers, 1);
                for (size_t batches : {1, 4, 8, 16}) {
                    const auto now = nearToFar(layers, batches);
                    note(1, now, .25 / pixels);
                    // The marks must leave the depths as they are without them. The next
                    // frame hides what lies behind one that is closed to 97 %.
                    hides += (one.open < .03) != (now.open < .03);
                    if (one.open < .5) deepest = std::max(deepest, std::abs(now.depth / (1 - now.open) / (one.depth / (1 - one.open)) - 1));
                    if (batches == 16) all += layers.size(), shaded += now.shaded;
                }
                faulty = std::max(faulty, std::abs(shown(nearToFar(layers, 16, true)) - shown(right)));
            }
            printf("%-18s", kind.name);
            for (double& s : spread) s = std::sqrt(s);
            plain = std::sqrt(plain);
            printf("%20.2f %6.2f %+6.2f %14.2f %20.2f %6.2f %+6.2f", worst[0], spread[0], mean[0], plain, worst[1], spread[1], mean[1]);
            printf(" %8.0f of %3.0f\n", shaded / pixels, all / pixels);
            if (zero) { // the others keep to the one draw, see rasterSplats()
                check(spread[1] < std::max(.8, plain), kind.name, "as good as far to near without shares", spread[1]);
                check(std::abs(mean[1]) < .3 + .5 * plain, kind.name, "nothing gets darker or brighter as a whole", mean[1]);
            }
            if (zero) check(hides == 0, kind.name, "land that hides others still does behind a cloud", hides);
            if (zero) check(deepest < .02, kind.name, "the marks keep the depth of the land", deepest);
            const auto closes = exact(std::vector<Layer>(size_t(kind.count), {1, kind.alpha(), 1, true, 0, 0})).passes < .0005;
            if (closes && kind.name[0] == 'e' && kind.clouds == 1) check(shaded < .95 * all, kind.name, "thin layers close a pixel", shaded / all);
        }
    }
    check(faulty > 2, "all", "a mark one batch too early shows", faulty);
    return bad != 0;
}

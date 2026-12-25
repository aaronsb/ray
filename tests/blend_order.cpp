// Splats blended from near to far, with closed pixels left out, against exact
// numbers and against the single draw from far to near.
using uint = unsigned;
#include <cmath>
using vec3 = double;
using std::floor;
#include "../shaders/includes/closed.glsl"
#include "../shaders/includes/last_color.glsl"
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
// What passes the splats, and what passes those that leave a depth. cover adds
// up as the depth does, so it loses the same share by rounding.
struct Pixel {
    double color = 0, passes = 1, depth = 0, open = 1, cover = 0;
    int shaded = 0;
    double middle() const { return depth / cover; }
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
    if (towardZero && std::abs(double(float(h))) > std::abs(x)) h = bits<qfloat16>(uint16_t(bits<uint16_t>(h) - 1));
    return float(h);
}
double covers(const Layer& l) { return half(l.alpha - splatShare(bits<uint>(l.x), bits<uint>(l.y), towardZero)); }

Pixel exact(const std::vector<Layer>& layers) {
    Pixel p;
    for (const auto& l : layers) {
        const double a = l.alpha, d = l.soft ? 0 : a;
        p.color += p.passes * a * l.color, p.passes *= 1 - a;
        p.depth += p.open * d * l.depth, p.cover += p.open * d, p.open *= 1 - d;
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

// The sum begins at the mean color of the last frame, below 0, as in
// traced_depth_color.frag. early plants a fault: a mark that already counts the
// batch to come.
Pixel nearToFar(const std::vector<Layer>& layers, size_t batches, double last, bool early = false) {
    Pixel p;
    last = lastColor(std::round(255 * std::clamp(last, 0., 1.)) / 255);
    p.color = half(-last);
    double passes = 1;
    for (size_t k = 0; k < batches; ++k) {
        const size_t from = layers.size() * k / batches, to = layers.size() * (k + 1) / batches;
        if (early)
            for (size_t i = from; i < to; ++i) passes *= 1 - layers[i].alpha;
        else passes = p.passes;
        if (k && passes <= openAt) break;
        for (size_t i = from; i < to; ++i) {
            const auto& l = layers[i];
            const double a = covers(l), d = l.soft ? 0 : a;
            p.color = half(p.passes * half(a * l.color) + p.color), p.passes = half(p.passes * (1 - a));
            const auto adds = [&](double& sum, double what) { sum = half(p.open * (l.soft ? 0 : half(l.alpha * what)) + sum); };
            adds(p.depth, l.depth), adds(p.cover, 1), p.open = half(p.open * (1 - d));
            ++p.shaded;
        }
    }
    p.color += last;
    if (p.passes <= openAt) p.color /= 1 - p.passes, p.passes = 0; // as splat_resolve.comp does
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
                          {"ridge behind", 700, [&] { return between(0, 1) < .3f ? between(.02f, .3f) : between(.004f, .03f); }, -.3f},
                          {"even 1/255 x 1024", 1024, even(1 / 255.f), 1},     {"storm at night", 225, mixed(.4f), 1, .03f}};
    double faulty = 0;
    for (const bool zero : {false, true}) {
        towardZero = zero;
        printf("half floats rounded %s\n%-18s %24s %16s %30s %24s %12s\n", zero ? "toward zero" : "to the nearest", "of 255: worst, spread, mean", "far to near, one draw", "without shares", "near to far, 1 to 16 batches", "in motion", "layers");
        for (const auto& kind : kinds) {
            constexpr int pixels = 1500;
            double worst[3]{}, spread[3]{}, mean[3]{}, plain = 0, hides = 0, deepest = 0, all = 0, shaded = 0;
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
                // At rest the last frame is right, and in motion it is a little off.
                const double last = right.color / std::max(.001, 1 - right.passes), moved = last + between(-.05f, .05f);
                const auto one = nearToFar(layers, 1, last);
                for (size_t batches : {1, 4, 8, 16}) {
                    const auto now = nearToFar(layers, batches, last);
                    note(1, now, .25 / pixels), note(2, nearToFar(layers, batches, moved), .25 / pixels);
                    // The next frame hides what lies behind land that is closed to 97 %.
                    // A mark may leave such land open, but must not close any, nor
                    // move its depth.
                    hides += one.open >= .03 && now.open < .03;
                    if (now.open < .03) deepest = std::max(deepest, std::abs(now.middle() / right.middle() - 1));
                    if (batches == 16) all += layers.size(), shaded += now.shaded;
                }
                faulty = std::max(faulty, std::abs(shown(nearToFar(layers, 16, last, true)) - shown(right)));
            }
            printf("%-18s", kind.name);
            for (double& s : spread) s = std::sqrt(s);
            plain = std::sqrt(plain);
            printf("%10.2f %6.2f %+6.2f %14.2f %16.2f %6.2f %+6.2f %16.2f %6.2f", worst[0], spread[0], mean[0], plain, worst[1], spread[1], mean[1], worst[2], spread[2]);
            printf(" %8.0f of %3.0f\n", shaded / pixels, all / pixels);
            check(spread[1] < .25 + 1.5 * spread[0], kind.name, "near to far is about as good as one draw", spread[1]);
            check(spread[2] < 1.2 + 1.5 * spread[0], kind.name, "and in motion too", spread[2]);
            check(std::abs(mean[1]) < .3, kind.name, "nothing gets darker or brighter as a whole", mean[1]);
            check(hides == 0, kind.name, "a mark closes no land that is open", hides);
            check(deepest < .03, kind.name, "land behind clouds keeps its depth", deepest);
            const auto closes = exact(std::vector<Layer>(size_t(kind.count), {1, kind.alpha(), 1, true, 0, 0})).passes < .0005;
            if (closes && kind.name[0] == 'e' && kind.clouds == 1) check(shaded < .95 * all, kind.name, "thin layers close a pixel", shaded / all);
        }
    }
    check(faulty > 2, "all", "a mark one batch too early shows", faulty);
    // Where the color of the last frame is quite another one, the sum is as coarse
    // as one that begins at 0, or coarser. Ray draws in one go after a jump, but an
    // edge in motion has this for a frame. Then each frame begins at what the one
    // before it has shown, with other places in the splats, and must neither drift
    // nor swing. Only cards that round toward zero draw this way.
    towardZero = true;
    printf("a wrong last color, of 255\n%-18s %21s %21s %21s %34s\n", "mean, worst", "black, first frame", "white, first frame", "opposite, first", "worst mean in frames 3, 6 to 30");
    for (const auto& kind : kinds) {
        constexpr int pixels = 150, frames = 30;
        double mean[3][frames]{}, worst[3]{};
        for (int k = 0; k < pixels; ++k) {
            std::vector<Layer> layers;
            const float base = between(.2f, .9f), behind = kind.light * between(0, 1);
            for (int i = 0; i < kind.count; ++i) {
                const float a = kind.alpha();
                const bool soft = kind.clouds < 0 ? i < -kind.clouds * kind.count : between(0, 1) < kind.clouds;
                if (a >= 1 / 255.f) layers.push_back({kind.light * std::clamp(base + between(-.15f, .15f), 0.f, 1.f), a, .5f + .02f * i, soft, 0, 0});
            }
            const auto right = exact(layers);
            for (int from : {0, 1, 2}) {
                double last = from < 2 ? from : right.color / std::max(.001, 1 - right.passes) < .5;
                for (int n = 0; n < frames; ++n) {
                    for (auto& l : layers) l.x = between(-3, 3), l.y = between(-3, 3);
                    const auto now = nearToFar(layers, 16, last);
                    const double shown = std::max(0., now.color), off = 255 * (shown + now.passes * behind - right.color - right.passes * behind);
                    mean[from][n] += off / pixels;
                    if (!n) worst[from] = std::max(worst[from], std::abs(off));
                    last = std::min(1., shown / std::max(.001, 1 - now.passes));
                }
            }
        }
        double first = 0, third = 0, later = 0;
        printf("%-18s", kind.name);
        for (int from : {0, 1, 2}) {
            printf(" %+12.2f %8.2f", mean[from][0], worst[from]);
            first = std::max(first, std::abs(mean[from][0])), third = std::max(third, std::abs(mean[from][2]));
            for (int n = 5; n < frames; ++n) later = std::max(later, std::abs(mean[from][n]));
        }
        printf(" %22.2f %10.2f\n", third, later);
        // Clouds have up to 225 layers. The others only bound the loss.
        check(first < (kind.count > 1000 ? 50 : kind.count > 225 ? 22 : 14), kind.name, "a wrong last color costs no more than this in its first frame", first);
        check(third < (kind.count > 1000 ? 6 : .6), kind.name, "and little in the third", third);
        check(later < .7, kind.name, "and the frames after it neither drift nor swing", later);
    }
    return bad != 0;
}

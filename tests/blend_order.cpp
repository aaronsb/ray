// Splats blended from near to far, with closed pixels left out, against exact
// numbers and against the order from far to near in half floats that came before.
#include "../shaders/includes/closed.glsl"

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
};
struct Pixel {
    double color = 0, alpha = 0, depth = 0, known = 0; // known is the alpha of the depths
    int shaded = 0;
};
// Cards may round half floats to the nearest or toward zero.
bool towardZero = false;
double half(double x) {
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

Pixel exact(const std::vector<Layer>& layers) {
    Pixel p;
    for (const auto& l : layers) {
        const double a = l.alpha, d = l.soft ? 0 : a;
        p.color += (1 - p.alpha) * a * l.color, p.alpha += (1 - p.alpha) * a;
        p.depth += (1 - p.known) * d * l.depth, p.known += (1 - p.known) * d;
    }
    return p;
}

Pixel before(const std::vector<Layer>& layers) {
    Pixel p;
    for (auto l = layers.rbegin(); l != layers.rend(); ++l) {
        const double a = half(l->alpha), d = l->soft ? 0 : a;
        p.color = half(half(l->color) * a + p.color * (1 - a)), p.alpha = half(a + p.alpha * (1 - a));
        p.depth = half(half(l->depth) * d + p.depth * (1 - d)), p.known = half(d + p.known * (1 - d));
        ++p.shaded;
    }
    return p;
}

// early plants a fault: a mark that already counts the batch to come.
Pixel nearToFar(const std::vector<Layer>& layers, size_t batches, bool early = false) {
    Pixel p;
    double mark = 1, color = 0, known = 0;
    for (size_t k = 0; k < batches; ++k) {
        const size_t from = layers.size() * k / batches, to = layers.size() * (k + 1) / batches;
        if (early)
            for (size_t i = from; i < to; ++i) {
                color += (1 - color) * layers[i].alpha;
                if (!layers[i].soft) known += (1 - known) * layers[i].alpha;
            }
        else color = p.alpha, known = p.known;
        if (k && color >= closedAt) mark = std::min<double>(mark, known < closedAt ? opaqueMark : closedMark);
        for (size_t i = from; i < to; ++i) {
            const auto& l = layers[i];
            if (!((l.soft ? skipSoft : skipAll) < mark)) continue;
            const double a = l.alpha, left = 1 - p.alpha, d = l.soft ? 0 : half(a), open = 1 - p.known;
            p.color = whole(p.color + left * (l.color * a / colorRange)), p.alpha = whole(p.alpha + left * a);
            p.depth = half(p.depth + open * half(l.depth * d)), p.known = half(p.known + open * d);
            ++p.shaded;
        }
    }
    p.color *= colorRange;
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
    };
    const Kind kinds[] = {{"thin air", 60, mixed(.05f), .5f},         {"forest", 80, mixed(.9f), .05f},         {"storm", 225, mixed(.4f), 1},
                          {"land behind", 200, mixed(.6f), -.7f},     {"even .01 x 100", 100, even(.01f), 1},   {"even .01 x 400", 400, even(.01f), 1},
                          {"even .02 x 225", 225, even(.02f), 1},     {"even .02 x 400", 400, even(.02f), 1},   {"even .04 x 100", 100, even(.04f), 1},
                          {"even .04 x 225", 225, even(.04f), 1},     {"even .04 x 400", 400, even(.04f), 1},   {"even land", 400, even(.04f), 0},
                          {"even 1/255 x 1024", 1024, even(1 / 255.f), 1}};
    double faulty = 0;
    for (const bool zero : {false, true}) {
        towardZero = zero;
        printf("half floats rounded %s\n%-18s %30s %30s %12s\n", zero ? "toward zero" : "to the nearest", "", "off by, of 255: before", "now, 1 to 16 batches", "layers");
        for (const auto& kind : kinds) {
            double worst = 0, worstBefore = 0, hides = 0, deepest = 0, all = 0, shaded = 0;
            for (int k = 0; k < 1500; ++k) {
                std::vector<Layer> layers;
                const float base = between(.2f, .9f), behind = between(0, 1);
                for (int i = 0; i < kind.count; ++i) {
                    const float a = kind.alpha();
                    const bool soft = kind.clouds < 0 ? i < -kind.clouds * kind.count : between(0, 1) < kind.clouds;
                    if (a >= 1 / 255.f) layers.push_back({std::clamp(base + between(-.15f, .15f), 0.f, 1.f), a, .5f + .02f * i, soft});
                }
                const auto shown = [&](const Pixel& p) { return 255 * (p.color + (1 - p.alpha) * behind); };
                const auto right = exact(layers), old = before(layers);
                worstBefore = std::max(worstBefore, std::abs(shown(old) - shown(right)));
                const auto one = nearToFar(layers, 1);
                for (size_t batches : {1, 4, 8, 16}) {
                    const auto now = nearToFar(layers, batches);
                    worst = std::max(worst, std::abs(shown(now) - shown(right)));
                    // The marks must leave the depths as they are without them. The next
                    // frame hides what lies behind one that is closed to 97 %.
                    hides += (one.known > .97) != (now.known > .97);
                    if (one.known > .5) deepest = std::max(deepest, std::abs(now.depth / now.known / (one.depth / one.known) - 1));
                    if (batches == 16) all += layers.size(), shaded += now.shaded;
                }
                faulty = std::max(faulty, std::abs(shown(nearToFar(layers, 16, true)) - shown(right)));
            }
            printf("%-18s %30.2f %30.2f %5.0f of %3.0f\n", kind.name, worstBefore, worst, shaded / 1500, all / 1500);
            check(worst < 1, kind.name, "the picture is right to a step of 255", worst);
            check(hides == 0, kind.name, "land that hides others still does behind a cloud", hides);
            check(deepest < .02, kind.name, "the marks keep the depth of the land", deepest);
            const auto closes = exact(std::vector<Layer>(size_t(kind.count), {1, kind.alpha(), 1, true})).alpha > .9995;
            if (closes && kind.name[0] == 'e' && kind.clouds == 1) check(shaded < .95 * all, kind.name, "thin layers close a pixel", shaded / all);
        }
    }
    check(faulty > 2, "all", "a mark one batch too early shows", faulty);
    return bad != 0;
}

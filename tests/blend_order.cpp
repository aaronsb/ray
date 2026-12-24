// Splats blended from near to far, with closed pixels left out, against the
// order from far to near, in half floats as on the graphics card.
#include "../shaders/includes/closed.glsl"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>
#include <qfloat16.h>

namespace {
struct Layer {
    float color, alpha, depth;
    bool soft; // clouds and sky, which leave no depth
};
struct Pixel {
    float color = 0, alpha = 0, depth = 0, known = 0; // known is the alpha of the depths
    int shaded = 0;
};
float half(float x) { return float(qfloat16(x)); }

Pixel farToNear(const std::vector<Layer>& layers) {
    Pixel p;
    for (auto l = layers.rbegin(); l != layers.rend(); ++l) {
        const float a = l->alpha, d = l->soft ? 0 : a;
        p.color = half(l->color * a + p.color * (1 - a)), p.alpha = half(a + p.alpha * (1 - a));
        p.depth = half(l->depth * d + p.depth * (1 - d)), p.known = half(d + p.known * (1 - d));
        ++p.shaded;
    }
    return p;
}

// early plants a fault: a mark that already counts the batch to come.
Pixel nearToFar(const std::vector<Layer>& layers, size_t batches, bool early = false) {
    Pixel p;
    float mark = 1, color = 0, known = 0;
    for (size_t k = 0; k < batches; ++k) {
        const size_t from = layers.size() * k / batches, to = layers.size() * (k + 1) / batches;
        if (early)
            for (size_t i = from; i < to; ++i) {
                color += (1 - color) * layers[i].alpha;
                if (!layers[i].soft) known += (1 - known) * layers[i].alpha;
            }
        else color = p.alpha, known = p.known;
        if (k && color >= closedAt) mark = std::min(mark, known < closedAt ? opaqueMark : closedMark);
        for (size_t i = from; i < to; ++i) {
            const auto& l = layers[i];
            if (!((l.soft ? skipSoft : skipAll) < mark)) continue;
            const float a = l.alpha, d = l.soft ? 0 : a, left = 1 - p.alpha, open = 1 - p.known;
            p.color = half(p.color + left * l.color * a), p.alpha = half(p.alpha + left * a);
            p.depth = half(p.depth + open * l.depth * d), p.known = half(p.known + open * d);
            ++p.shaded;
        }
    }
    return p;
}
} // namespace

int main() {
    int bad = 0;
    const auto check = [&](bool ok, const char* what, double found) {
        if (!ok) printf("wrong: %s, %.4f\n", what, found), ++bad;
    };
    std::mt19937 random(5);
    const auto between = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(random); };
    double faulty = 0;
    // Thin air, a forest, a deep storm, and land behind a storm.
    for (const auto& [name, count, peak, clouds] : {std::tuple{"thin", 60, .05f, .5f}, {"forest", 80, .9f, .05f}, {"storm", 225, .4f, 1.f}, {"land behind", 200, .6f, .7f}}) {
        double worst = 0, depths = 0, deepest = 0, before = 0, after = 0;
        for (int k = 0; k < 4000; ++k) {
            std::vector<Layer> layers;
            const float base = between(.2f, .9f), behind = between(0, 1);
            for (int i = 0; i < count; ++i) {
                // As a footprint gives them, cut off at a step of 255.
                const float a = std::min(.99f, between(.02f, peak) * std::exp(-.5f * between(0, 11)));
                const bool soft = clouds == .7f ? i < .7f * count : between(0, 1) < clouds;
                if (a >= 1 / 255.f) layers.push_back({std::clamp(base + between(-.15f, .15f), 0.f, 1.f), a, .5f + .02f * i, soft});
            }
            const auto shown = [&](const Pixel& p) { return 255 * (p.color + (1 - p.alpha) * behind); };
            const auto old = farToNear(layers);
            for (size_t batches : {1, 4, 8, 16}) {
                const auto now = nearToFar(layers, batches);
                worst = std::max(worst, double(std::abs(shown(now) - shown(old))));
                // The next frame hides what lies behind a depth that is closed to 97 %.
                if (std::abs(old.known - .97f) > .004f) depths += (old.known > .97f) != (now.known > .97f);
                if (old.known > .5f) deepest = std::max(deepest, double(std::abs(now.depth / now.known / (old.depth / old.known) - 1)));
                if (batches == 16) before += old.shaded, after += now.shaded;
            }
            faulty = std::max(faulty, double(std::abs(shown(nearToFar(layers, 16, true)) - shown(old))));
        }
        check(worst < 2, "the picture stays the same", worst);
        check(depths == 0, "land that hides others still does behind a cloud", depths);
        check(deepest < .02, "the depth of the land stays the same", deepest);
        if (count > 100) check(after < .9 * before, "closed pixels save work", after / before);
        printf("%-12s off by %.2f of 255 and %.2f %% of the depth at most, %.0f of %.0f layers shaded\n", name, worst, 100 * deepest, after / 4000, before / 4000);
    }
    check(faulty > 2, "a mark one batch too early shows", faulty);
    return bad != 0;
}

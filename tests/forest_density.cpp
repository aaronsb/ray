// An even forest has the same density everywhere in its tile, also along the
// edges, in a tile that lies turned or skewed, and beside a clearing. Where that
// failed, each tile had a lighter seam around it.
#include "forest_density.h"
#include "stand_transition.h"
#include <cstdio>
#include <random>

int main() {
    int bad = 0;
    using namespace stand_transition;
    if (coarse(780,1000) != 0 || coarse(1000,1000) != 255 || coarse(1200,1000) != 255) ++bad;
    int previous = 0;
    for (int distance = 700; distance <= 1100; ++distance) {
        const auto fade = coarse(float(distance),1000);
        if (fade < previous || fade - previous > 2) ++bad;
        previous = fade;
        for (bool alone : {false,true}) {
            const auto packed = pack(alone,37,fade);
            const unsigned count = alone ? 1 : 64;
            const auto run = ((packed >> 1) << 8) | count; // cullLevels
            if ((packed & 1u) != alone || level(packed) != 37 || (run & 255u) != count ||
                ((run >> 8) & 65535u) != 37 || (run >> 24) != fade) ++bad;
            const auto parent = pack(alone,4,255 - fade);
            if ((run >> 24) + (parent >> 17) != 255) ++bad;
        }
    }
    // Follow a group through cullLevels and sampleLight. The middle
    // page can both replace its children and give way to its parent.
    for (float reach : {220.f, 600.f, 1152.f, 4096.f, 16000.f}) {
        const unsigned inner = rangeCode(reach), outer = rangeCode(reach * 2);
        const float decoded = std::exp2(float(inner) / 16);
        if (!inner || outer >= 255 || inner >= outer || decoded > reach || decoded < .95f*reach) ++bad;
        for (unsigned ranges : {inner, inner << 8, inner | (outer << 8)}) {
            for (bool alone : {false,true}) {
                const unsigned packed = band(alone, 37, ranges);
                const unsigned count = alone ? 1 : 64;
                const unsigned run = (packed >> 1 << 8) | count;
                if ((packed & 1u) != alone || level(packed) != 37 || (run & 255u) != count ||
                    !(run & 32768u) || (run >> 16) != ranges || ((run >> 8) & 127u) != 37) ++bad;
            }
        }
    }
    // Zero and full shares have no stray pixels. At any intermediate
    // depth, both halves and the open-ended middle partition the screen.
    for (int i = 0; i < 256; ++i) {
        const float sample = (i + .5f) / 256.f;
        for (int j = 0; j <= 100; ++j) {
            const float upper = coarse(float(j), 50) / 255.f;
            const float lower = coarse(float(j), 100) / 255.f;
            if ((sample >= upper) + (sample >= lower && sample < upper) + (sample < lower) != 1) ++bad;
        }
    }
    std::mt19937 random(1);
    std::uniform_real_distribution<float> any(0, 1);
    constexpr int side = 65, many = 160000;
    constexpr float density = 5;
    for (const float size : {256.f, 1024.f, 8192.f})
        for (const float turned : {0.f, .4f})
            for (const float skewed : {0.f, .2f})
                for (const float share : {1.f, .5f}) { // of the tile that bears trees
                    const QVector3D x(std::cos(turned), 0, std::sin(turned)), z(-std::sin(turned) + skewed, 0, std::cos(turned));
                    const auto at = [&](float a, float b) { return size * ((a - .5f) * x + (b - .5f) * z); };
                    std::vector<QVector3D> ground;
                    for (int j = 0; j < side; ++j)
                        for (int i = 0; i < side; ++i) ground.push_back(at(i / 64.f, j / 64.f));
                    const float area = size * size * std::abs(QVector3D::crossProduct(x, z).y()) * share;
                    SplatLevels forest;
                    std::vector<std::array<float, 2>> place;
                    for (int k = 0; k < many; ++k) {
                        const float a = any(random) * share, b = any(random);
                        const auto p = at(a, b);
                        SplatLevels::Splat s{};
                        s.at[0] = p.x(), s.at[1] = 10 + 6 * (any(random) - .5f), s.at[2] = p.z();
                        for (int q : {0, 3, 5}) s.shape[q] = 1;
                        s.area = density * area / many;
                        forest.splats.push_back(s), place.push_back({a, b});
                    }
                    forest.levels.push_back({0, uint32_t(many), 1});
                    forest_density::crowns(forest, ground, QVector3D(0, 1, 0), false);
                    // Inside, and along the edges of the tile where trees stand on them.
                    const float row = 1 / 64.f;
                    double sum[5]{};
                    long count[5]{};
                    for (int k = 0; k < many; ++k) {
                        const auto [a, b] = place[k];
                        const float edge[4] = {a, 1 - a, b, 1 - b}, off = share - a; // from the clearing
                        const float over = (forest.splats[k].normal & 1023) / 16.f; // as in placeLevel()
                        if (share < 1 && off < 4 * row) continue;
                        const auto add = [&](int n) { sum[n] += over, ++count[n]; };
                        if (std::min({edge[0], edge[1], edge[2], edge[3]}) > 4 * row) add(4);
                        for (int e = 0; e < 4; ++e)
                            if (edge[e] < row) add(e);
                    }
                    printf("%5.0f m, turned %.1f, skewed %.1f, trees on %3.0f %%: %.2f inside, at the edges", size, turned, skewed, 100 * share, sum[4] / count[4]);
                    bool wrong = std::abs(sum[4] / count[4] - density) > .02 * density;
                    for (int e = 0; e < 4; ++e)
                        if (count[e]) printf(" %.2f", sum[e] / count[e]), wrong |= std::abs(sum[e] / count[e] - density) > .06 * density;
                    puts(wrong ? "  WRONG" : ""), bad += wrong;
                }
    return bad > 0;
}

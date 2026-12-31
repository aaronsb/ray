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
    {
        using namespace forest_density;
        static_assert(fitsClose(51200, 800) && !fitsClose(51201, 800));
        std::vector<SplatLevels::Level> levels{{0,64,.2f}, {64,16,5.f}, {80,4,8.f}};
        CrownSpacing spacing;
        spacing.apply(levels);
        if (levels[1].sigma != 5.f) ++bad;
        spacing.add(4, 4, 1);
        spacing.add(1, 4, 2); // equal projected area, double width
        spacing.apply(levels);
        if (levels[0].sigma != .2f || levels[1].sigma != .375f || levels[2].sigma != 8.f) ++bad;
        levels[1].sigma = .1f;
        spacing.apply(levels);
        if (levels[1].sigma != .1f) ++bad;
        levels.resize(1);
        spacing.apply(levels);
        if (levels.front().sigma != .2f) ++bad;
    }
    if (coarse(780,1000) != 0 || coarse(1000,1000) != 255 || coarse(1200,1000) != 255) ++bad;
    if (sheet(0,220) || sheet(132,220) || sheet(300,0) ||
        sheet(220,220)!=255 || std::abs(int(sheet(176,220))-128)>1) ++bad;
    // For coincident fine and coarse centres check the CPU suppression
    // against the visible shader's smoothstep(.6,1.,distance/range).
    for (float distance : {150.f, 180.f, 200.f, 240.f, 285.f, 300.f, 340.f}) {
        const float t = std::clamp((distance - 180.f) / 120.f, 0.f, 1.f);
        const auto fine = pack(false, 7, sheet(distance, 300.f));
        const float kept = 1.f - float(fine >> 17) / 255.f;
        if (std::abs(kept + t*t*(3.f - 2.f*t) - 1.f) > .501f / 255.f) ++bad;
    }
    for (bool alone : {false,true}) {
        const auto cached = pack(alone, 9, 123, true);
        const unsigned count = alone ? 1 : 64;
        const auto run = (cached >> 1 << 8) | ((cached >> 25) << 7) | count;
        if (level(cached) != 9 || (run & 127u) != count || !(run & 128u) ||
            ((run >> 8) & 65535u) != 9 || (run >> 24) != 123) ++bad;
    }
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

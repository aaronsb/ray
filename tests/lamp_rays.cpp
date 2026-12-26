// The cached shadow of a lamp on a flat surface: that neighboring cells agree
// while the lamp moves and after it has stopped, and that the shadow keeps up.
// The rules are those of the shaders. One pixel is 1.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <random>
#include <vector>

namespace shader {
using uint = uint32_t;
struct uvec2 {
    uint x = 0, y = 0;
    uvec2() = default;
    uvec2(uint x, uint y) : x(x), y(y) {}
};
float max(float a, float b) { return std::max(a, b); }
float min(float a, float b) { return std::min(a, b); }
#include "../shaders/includes/field/lamp_rays.glsl"
} // namespace shader

namespace {
using shader::uvec2;
constexpr int width = 320, height = 64, small = 2, wide = 8;
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) printf("FAILED: %s\n", what), ++failures;
}

struct Surface {
    double edge = 60, soft; // where the shadow ends, and how wide its soft part is
    uint32_t frame = 100, moved = 0;
    std::mt19937 random;
    std::vector<uvec2> own{width / small * height / small}, broad{width / wide * height / wide};
    std::vector<float> seen = std::vector<float>(own.size());

    Surface(double soft, int seed) : soft(soft), random(seed) { frame += 1000 * seed; }
    double lit(double x) const { return std::clamp((x - edge) / soft + .5, 0., 1.); }
    double chance() { return std::uniform_real_distribution<double>()(random); }

    void step(double by) {
        if (by) edge += by, moved = frame + 1;
        const uint32_t since = shader::sinceMove(frame, moved);
        const bool moves = since < shader::lampFollows;
        struct Ray {
            size_t own, broad;
            double x;
        };
        std::vector<Ray> rays;
        if (moves) {
            for (auto& r : own) r = shader::keepRays(r, 4, random());
            for (auto& r : broad) r = shader::keepRays(r, shader::wideKeeps(since), random());
        }
        for (int j = 0; j < height / small; ++j)
            for (int i = 0; i < width / small; ++i) {
                const size_t k = size_t(j * (width / small) + i), b = size_t(j * small / wide * (width / wide) + i * small / wide);
                // As lampSeen() asks: all pixels of a cell together for about two.
                const double often = !own[k].x ? 1 : own[k].x < 12 ? (moves ? .5 : .25) : 1 / 64.;
                for (int p = 0; p < small * small; ++p)
                    if (chance() < often * 2 / (small * small)) rays.push_back({k, b, i * small + p % small + .5});
                seen[k] = shader::lampShare(own[k], broad[b], since);
            }
        for (const auto& r : rays) {
            const bool free = chance() < lit(r.x);
            own[r.own] = shader::addRay(own[r.own], free, random() % 15), broad[r.broad] = shader::addRay(broad[r.broad], free, random() % 15);
        }
        ++frame;
    }
    // Around the edge: the share of neighbors along it, in percent, that differ
    // by more than a quarter of the light, and how many pixels the shadow is behind.
    void judge(double& grain, double& behind) const {
        const int from = std::max(0, int(edge - 60) / small), to = std::min(width / small, int(edge + 30) / small);
        int pairs = 0, apart = 0;
        double less = 0;
        for (int j = 0; j + 1 < height / small; ++j)
            for (int i = from; i < to; ++i) {
                const size_t k = size_t(j * (width / small) + i);
                ++pairs, apart += std::abs(seen[k] - seen[k + width / small]) > .25f;
                less += seen[k] - lit(i * small + 1);
            }
        grain += 100. * apart / pairs, behind += std::abs(less) * small / (height / small - 1);
    }
};
} // namespace

int main() {
    using namespace shader;
    for (uint n = 0; n <= 15; ++n)
        for (uint y = 0; y <= n; ++y)
            for (uint dice = 0; dice < 15; ++dice) {
                const auto more = addRay({n, y}, dice % 2, dice), less = keepRays({n, y}, 4, dice);
                if (more.x > 15 || more.y > more.x || less.x > 4 || less.y > less.x) check(false, "the counts fit into 4 bits, and no more rays are free than there are");
                if ((y == 0 && !(dice % 2) && more.y) || (y == n && dice % 2 && more.y != more.x)) check(false, "all dark stays dark, and all lit stays lit");
            }
    check(sinceMove(500, 0) > 1000000 && sinceMove(500, 501) == 0 && sinceMove(516, 501) == lampFollows, "a lamp counts as moving for 16 frames");
    check(lampShare({0, 0}, {0, 0}, 0) == .5f && std::abs(lampShare({0, 0}, {1, 1}, 0) - 1) < 1e-6f && lampShare({12, 6}, {15, 15}, 50) == .5f, "without rays it is half, then what the wide cell says, and in the end the small one decides");

    for (const double soft : {2., 20.}) {
        for (const double by : {.5, 2.}) {
            double grain = 0, behind = 0;
            Surface s(soft, 1);
            for (int t = 0; t < 80; ++t) {
                s.step(by);
                if (t >= 30) s.judge(grain, behind);
            }
            grain /= 50, behind /= 50;
            printf("Soft edge of %.0f pixels, moving by %.1f a frame: %.1f%% of the neighbors differ, and the shadow is %.1f pixels behind\n", soft, by, grain, behind);
            check(grain < 1, "neighbors agree while the lamp moves");
            check(behind < 4 * by, "the shadow is less than four frames behind");
        }
        constexpr int runs = 6, last = 200;
        std::vector<double> after(last + 1);
        for (int seed = 1; seed <= runs; ++seed) {
            Surface s(soft, seed);
            for (int t = 0; t < 60; ++t) s.step(1);
            for (int t = 1; t <= last; ++t) {
                double behind = 0;
                s.step(0), s.judge(after[size_t(t)], behind);
            }
        }
        for (auto& g : after) g /= runs;
        const double most = *std::max_element(after.begin() + 1, after.begin() + 40);
        printf("After it has stopped: %.1f%% at frame 14, %.1f%% at 16, %.1f%% at 24, %.1f%% at 48, %.1f%% at 200\n", after[14], after[16], after[24], after[48], after[last]);
        check(after[16] < 2, "the grain does not come back when the lamp stops");
        check(most < after[last] + 1, "nor soon after");
    }
    if (failures) return printf("%d failed\n", failures), 1;
    printf("lamp rays ok\n");
}

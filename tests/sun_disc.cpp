// The disc of the sun behind a slab of cloud, with the curve and the shares that
// the shader compiles. tests/land.py looks at real clouds.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <initializer_list>

using std::exp;
#include "../shaders/includes/display_curve.glsl"

int main() {
    int bad = 0;
    const auto check = [&](bool ok, const char* what, double found) {
        if (!ok) printf("wrong: %s, %.4f\n", what, found), ++bad;
    };
    // As splat_resolve.comp, in steps of a display: the disc through a cloud, and
    // the cloud beside it. The sky holds the sun at 20 and is pressed first.
    const auto shown = [](float light) { return 255 * std::pow(std::min(1.f, pressPeak(light)), 1 / 2.2f); };
    const auto seen = [&](float sky, float cloud, float depth, float solid, bool behind) {
        const float leaf = .05f, through = std::exp(-depth), under = std::pow(pressPeak(sky), 1 / 2.2f), over = (1 - through) * std::pow(pressPeak(cloud), 1 / 2.2f);
        const float light = std::pow((1 - solid) * (over + through * under) + solid * std::pow(leaf, 1 / 2.2f), 2.2f);
        const float sun = pressPeak(freePeak(light) + (behind ? 20 * discShare((1 - solid) * through, 0, solid) : 0));
        return 255 * std::pow(std::min(1.f, light + (sun - light) * discOpen(solid)), 1 / 2.2f);
    };
    const auto disc = [&](float cloud, float depth) { return seen(20, cloud, depth, 0, true); };
    const auto stands = [&](float cloud, float depth, float solid, bool behind) { return seen(20, cloud, depth, solid, behind) - seen(.3f, cloud, depth, 0, false); };
    for (const float cloud : {.15f, .4f, .7f}) {
        printf("cloud of %.2f:", cloud);
        float last = 300;
        for (int depth = 0; depth <= 14; depth += 2) {
            const float now = disc(cloud, float(depth));
            printf(" %.1f", stands(cloud, float(depth), 0, true));
            check(now <= last + .1f, "more cloud never makes the sun brighter", now);
            last = now;
        }
        printf("\n");
        check(stands(cloud, 6, 0, false) < 2, "without its own light the disc is gone at a depth of 6", stands(cloud, 6, 0, false));
        check(stands(cloud, 6, 0, true) > 30, "a depth of 6 leaves a clear disc", stands(cloud, 6, 0, true));
        check(stands(cloud, 8, 0, true) > 8, "a depth of 8 leaves some of it", stands(cloud, 8, 0, true));
        check(stands(cloud, 13, 0, true) < 1, "a depth of 13 leaves nothing", stands(cloud, 13, 0, true));
    }
    // Leaves: the more they cover, the less is left, evenly and without glitter.
    printf("behind leaves that cover 0, .1 to 1:");
    float before = 256;
    for (int k = 0; k <= 10; ++k) {
        const float now = seen(20, .4f, 0, k / 10.f, true), plain = seen(20, .4f, 0, k / 10.f, false);
        printf(" %.0f", now);
        check(now < before && before - now < 80, "the sun goes evenly behind leaves", now);
        check(now - plain < 60, "a small gap does not glitter", now - plain);
        before = now;
    }
    printf("\n");
    check(seen(20, .4f, 0, .5f, true) > 150, "half a pixel of leaves leaves half of the sun", seen(20, .4f, 0, .5f, true));
    check(discOpen(.97f) == 0 && discOpen(1) == 0, "a closed crown hides the sun", discOpen(.97f));
    check(shown(.3f + 20 * discShare(.01f, 30, 0)) - shown(.3f) < 1, "a storm hides the sun, however few splats draw it", shown(.3f + 20 * discShare(.01f, 30, 0)));
    check(discShare(.01f, 2, 0) == discBehind * .01f, "splats draw the edge", discShare(.01f, 2, 0));
    for (float light = .1f; light < 8; light *= 1.3f) check(std::abs(freePeak(pressPeak(light)) / light - 1) < .01, "the curve and its way back agree", freePeak(pressPeak(light)) / light);
    return bad != 0;
}

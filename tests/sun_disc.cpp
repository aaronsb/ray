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
        const float through = std::exp(-depth), under = std::pow(pressPeak(sky), 1 / 2.2f), over = (1 - through) * std::pow(pressPeak(cloud), 1 / 2.2f);
        return shown(freePeak(std::pow(over + through * under, 2.2f)) + (behind ? 20 * discShare(through, 0, solid) : 0));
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
    check(discShare(1, 0, .5f) == 0 && discShare(1, 0, .97f) == 0, "leaves hide the sun", discShare(1, 0, .5f));
    check(shown(.3f + 20 * discShare(.01f, 30, 0)) - shown(.3f) < 1, "a storm hides the sun, however few splats draw it", shown(.3f + 20 * discShare(.01f, 30, 0)));
    check(discShare(.01f, 2, 0) == discBehind * .01f, "splats draw the edge", discShare(.01f, 2, 0));
    for (float light = .1f; light < 8; light *= 1.3f) check(std::abs(freePeak(pressPeak(light)) / light - 1) < .01, "the curve and its way back agree", freePeak(pressPeak(light)) / light);
    return bad != 0;
}

// The disc of the sun behind a slab of cloud, behind leaves and in a glow of
// haze, with the curve and the shares that the shader compiles. tests/land.py
// looks at real clouds.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <initializer_list>

using std::exp, std::log;
#include "../shaders/includes/display_curve.glsl"

using Color = std::array<float, 3>;
static float brightest(const Color& c) { return std::max({c[0], c[1], c[2]}); }
static Color times(Color c, float x) { for (float& k : c) k *= x; return c; }
// As displayRGB in ray.comp.
static Color pressed(const Color& c) { return times(c, pressPeak(brightest(c)) / std::max(1e-6f, brightest(c))); }
static float code(float x) { return std::pow(std::clamp(x, 0.f, 1.f), 1 / 2.2f); }
static float bright(const Color& c) { return .299f * c[0] + .587f * c[1] + .114f * c[2]; } // of display colors

// As pass 7 of splat_resolve.comp, from 0 to 255: sky or cloud, then leaves, with or without the sun behind.
static Color seen(const Color& sky, const Color& cloud, float depth, float solid, const Color& sun, float mapped = 0) {
    constexpr float leaf = .05f;
    const float through = std::exp(-depth);
    const Color a = pressed(sky), b = pressed(cloud);
    Color light;
    for (int k = 0; k < 3; ++k) light[k] = std::pow((1 - solid) * ((1 - through) * code(b[k]) + through * code(a[k])) + solid * code(leaf), 2.2f);
    const float glow = brightest(light), share = discShare((1 - solid) * through, mapped, solid);
    Color both = times(light, freePeak(glow) / glow), out;
    for (int k = 0; k < 3; ++k) both[k] += share * sun[k];
    for (int k = 0; k < 3; ++k) out[k] = 255 * code(light[k] + (discChannel(light[k], glow, both[k], brightest(both)) - light[k]) * discOpen(solid));
    return out;
}

int main() {
    int bad = 0;
    const auto check = [&](bool ok, const char* what, double found) {
        if (!ok) printf("wrong: %s, %.4f\n", what, found), ++bad;
    };
    constexpr Color none{}, high{20, 17, 12}, blue{.15f, .2f, .3f};
    for (const float gray : {.15f, .4f, .7f}) {
        const Color cloud{gray, .95f * gray, .87f * gray};
        const auto stands = [&](float depth, float mapped = 0) { return bright(seen(blue, cloud, depth, 0, high, mapped)) - bright(seen(blue, cloud, depth, 0, none)); };
        printf("cloud of %.2f:", gray);
        float last = 300;
        for (int depth = 0; depth <= 14; depth += 2) {
            const float now = bright(seen(blue, cloud, float(depth), 0, high));
            printf(" %.1f", stands(float(depth)));
            check(now <= last + 4, "more cloud hides more of the sun", now);
            last = now;
        }
        printf("\n");
        check(stands(6) > 25, "a depth of 6 leaves a clear disc", stands(6));
        check(stands(7) > 5, "a depth of 7 leaves some of it", stands(7));
        check(stands(9.5f) < 1 && stands(4, 9.5f) < 1, "a dark cumulus hides the sun", std::max(stands(9.5f), stands(4, 9.5f)));
        check(stands(4.6f, 30) < 1, "a storm hides the sun, however few splats draw it", stands(4.6f, 30));
    }
    check(std::abs(discShare(.01f, 2, 0) / discBehind - .01f) < 1e-4f, "splats draw the edge", discShare(.01f, 2, 0));
    check(std::abs(discShare(1, 30, 0) / discBehind - 1) < 1e-4f, "the sun shows in a gap that the map is too coarse for", discShare(1, 30, 0));
    for (float depth = 0, last = 1e9f; depth < 12; depth += .1f) {
        const float now = discShare(std::exp(-depth), 9, 0);
        check(now <= last * 1.0001f, "the sun fades evenly from the gap into the cloud", now);
        last = now;
    }

    // Leaves: the more they cover, the less is left, evenly and without glitter.
    printf("behind leaves that cover 0, .1 to 1:");
    float before = 256;
    for (int k = 0; k <= 10; ++k) {
        const float now = bright(seen(blue, blue, 0, k / 10.f, high)), plain = bright(seen(blue, blue, 0, k / 10.f, none));
        printf(" %.0f over %.0f", now, plain);
        check(now < before && before - now < 80, "the sun goes evenly behind leaves", now);
        check(k < 9 || now - plain < 60, "a small gap does not glitter", now - plain);
        before = now;
    }
    printf("\n");
    check(bright(seen(blue, blue, 0, .5f, high)) > 150, "half a pixel of leaves leaves half of the sun", bright(seen(blue, blue, 0, .5f, high)));
    check(discOpen(.97f) == 0 && discOpen(1) == 0, "a closed crown hides the sun", discOpen(.97f));

    // A low sun is orange and the haze around it bright. Whatever the exposure
    // does, no channel of the disc is darker than the haze. The last column says
    // what is left to see when the haze itself is at the end of the display.
    for (const Color& sun : {Color{20, 11, 4}, Color{6, 2, .3f}, Color{1, .2f, .01f}}) {
        printf("sun of %.0f %.1f %.2f over haze of .1 to 25.6:", sun[0], sun[1], sun[2]);
        for (float haze = .1f; haze < 30; haze *= 2)
            for (const Color& tint : {Color{1, .95f, .85f}, Color{1, .8f, .45f}}) {
                const Color sky = times(tint, haze), disc = seen(sky, sky, 0, 0, sun), beside = seen(sky, sky, 0, 0, none);
                for (int k = 0; k < 3; ++k) check(disc[k] >= beside[k] - .01f, "the sun is never darker than its glow", disc[k] - beside[k]);
                if (tint[2] < .5f) printf(" %.0f", bright(disc) - bright(beside));
            }
        printf("\n");
    }
    // Beside a dark cloud or a dim sky the sun keeps its color. Only a glow above .6 whitens it.
    for (float glow = .05f; glow < .6f; glow += .05f)
        for (const float peak : {2.f, 20.f, 1000.f}) {
            const float now = discChannel(0, glow, .3f * peak, peak), kept = .3f * pressPeak(peak);
            check(std::abs(now - kept) < 1e-4f, "the sun keeps its color beside a dim sky", now - kept);
        }
    check(discChannel(0, 1, 300, 1000) > .95f, "beside a white glow the sun turns white", discChannel(0, 1, 300, 1000));
    check(freePeak(1) > 8 && freePeak(1) < 10 && std::isfinite(freePeak(1.01f)), "the way back from white ends", freePeak(1));
    for (float light = .1f; light < 8; light *= 1.3f) check(std::abs(freePeak(pressPeak(light)) / light - 1) < .01, "the curve and its way back agree", freePeak(pressPeak(light)) / light);
    return bad != 0;
}

// The depth buffer in front of the splats of a land may only drop what the
// comparison in splat_color.frag drops too, at any distance.
using uint = unsigned;
#include "../shaders/includes/traced_depth.glsl"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

namespace {
uint bits(float x) {
    uint b;
    std::memcpy(&b, &x, 4);
    return b;
}
} // namespace

int main() {
    int bad = 0;
    std::mt19937 random(7);
    std::uniform_real_distribution<double> power(-2, 10.1); // from 1 cm to beyond the reach of a ray, ten million kilometers
    std::uniform_int_distribution<int> near(-300, 300);
    int hidden = 0, dropped = 0;
    const auto test = [&](float splat, float front) {
        const float s = splatDepth(bits(splat)), t = tracedDepth(bits(front));
        const bool keeps = splat <= front, drops = s > t;
        // Room for three roundings of the rasterizer.
        const float rounded = std::nextafter(std::nextafter(std::nextafter(s, 2.f), 2.f), 2.f);
        if (keeps && rounded > t) ++bad, printf("wrong: no room to round a splat at %.9g before a hit at %.9g\n", splat, front);
        if (keeps && drops) ++bad, printf("wrong: a splat at %.9g is dropped before a hit at %.9g\n", splat, front);
        if (!(s > 0 && t < 1)) ++bad, printf("wrong: %.9g and %.9g do not fit the buffer\n", splat, front);
        hidden += !keeps, dropped += drops;
    };
    for (int k = 0; k < 2000000 && bad < 10; ++k) {
        const float front = float(std::pow(10, power(random)));
        test(float(std::pow(10, power(random))), front); // anywhere
        // The next floats before and behind the hit.
        uint b = bits(front) + uint(near(random));
        float splat;
        std::memcpy(&splat, &b, 4);
        const int before = hidden, early = dropped;
        test(splat, front);
        hidden = before, dropped = early;
        // A splat more than 1/8192 of the distance behind it is gone.
        if (splatDepth(bits(front * (1 + 1 / 8192.f))) <= tracedDepth(bits(front))) ++bad, printf("wrong: behind %.9g the buffer keeps too much\n", front);
    }
    printf("the depth buffer drops %.4f of the hidden splats\n", double(dropped) / hidden);
    if (dropped < .999 * hidden) ++bad;
    return bad != 0;
}

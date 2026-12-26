// What the air of the Earth leaves of the sun, as Ray counts it. Ray takes the
// color and the strength of a scene's sun as the light on the ground where the
// scene starts, at the height that the sun has there, and works out from that how
// bright it is above the air and anywhere else. So the same star needs other
// numbers at each hour.
//
// The numbers come from AirTables in Ray's src/apps/ray/air_tables.h with haze
// .000025, that of continents.scene. test.cpp works the first table out again.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace air {
using Light = std::array<double, 3>; // red, green, blue
constexpr double haze = .000025, least = .02;

// Ray counts a sun that is lower than this, or below the horizon, as one at 30 degrees.
inline double counted(double sine) { return sine < least ? .5 : std::min(sine, 1.); }

// The share of the sun that reaches the sea, by the sine of its height. Steps are even in the logarithm, and off by 1 % at most.
inline Light sun(double sine) {
    constexpr int count = 17;
    static constexpr double table[count][3] = {{0.07633, 0.0184, 0.0005721}, {0.1013, 0.02785, 0.001205}, {0.1338, 0.0424, 0.002612}, {0.1752, 0.06422, 0.005687}, {0.2258, 0.09565, 0.01213}, {0.2855, 0.1388, 0.02473},
        {0.3529, 0.1947, 0.04723}, {0.4256, 0.2625, 0.08342}, {0.5005, 0.3394, 0.1356}, {0.574, 0.4212, 0.2031}, {0.6426, 0.503, 0.2827}, {0.7048, 0.5809, 0.369}, {0.7587, 0.6518, 0.4563}, {0.8049, 0.7144, 0.5399},
        {0.8434, 0.768, 0.6166}, {0.8749, 0.813, 0.6845}, {0.9006, 0.8502, 0.743}};
    const double x = std::log(counted(sine) / least) / std::log(1 / least) * (count - 1);
    const int i = std::clamp(int(x), 0, count - 2);
    Light out;
    for (int c = 0; c < 3; ++c) out[c] = std::max(1e-3, std::exp(std::log(table[i][c]) * (1 - x + i) + std::log(table[i + 1][c]) * (x - i))); // Ray stops at .001 too
    return out;
}

// How bright the sky is over the sea, in units of its own. Ray has the same steps.
inline Light sky(double sine) {
    constexpr int count = 17;
    static constexpr double table[count][3] = {{1.73e-07, 5.364e-08, 1.288e-09}, {0.001213, 0.0006497, 7.416e-05}, {0.003966, 0.003728, 0.001827}, {0.006182, 0.00685, 0.005276}, {0.008013, 0.009477, 0.008925}, {0.009623, 0.01172, 0.01229},
        {0.01109, 0.01369, 0.01532}, {0.01248, 0.0155, 0.01806}, {0.01381, 0.01717, 0.02057}, {0.0151, 0.01876, 0.0229}, {0.01637, 0.02029, 0.02508}, {0.01761, 0.02176, 0.02715}, {0.01883, 0.02319, 0.02913}, {0.02004, 0.0246, 0.03103},
        {0.02125, 0.02597, 0.03286}, {0.02244, 0.02733, 0.03465}, {0.02363, 0.02868, 0.03639}};
    const double x = (.5 + .5 * counted(sine)) * 31 - 15;
    const int i = std::clamp(int(x), 0, count - 2);
    Light out;
    for (int c = 0; c < 3; ++c) out[c] = table[i][c] * (1 - x + i) + table[i + 1][c] * (x - i);
    return out;
}

// By what to multiply the color of a sun that is right at one height, so that it is the same star at another one.
inline Light carried(double from, double to) {
    const auto a = sun(from), b = sun(to);
    return {b[0] / a[0], b[1] / a[1], b[2] / a[2]};
}
// The same for the light of the sky, for which a scene has one number and no color. The number that is right for green
// would give too much blue below a low sun, so blue never gets more than half as much again as it should.
inline double carriedSky(double from, double to) {
    const auto a = sky(from), b = sky(to);
    return std::min(b[1] / a[1], 1.5 * b[2] / a[2]);
}

// What a scene says of its sun: the color, and the light of the sky, which Ray calls ambient.
struct Given { Light color; double sky; };
// The one way in for a Ray that counts from the start of the scene: numbers that hold for a sun `stated` high (its sine),
// for one that stands `start` high there. A Ray that counts them for the same height at every hour must not go through here.
inline Given atStart(const Given& is, double stated, double start) {
    const auto by = carried(stated, start);
    return {{is.color[0] * by[0], is.color[1] * by[1], is.color[2] * by[2]}, is.sky * carriedSky(stated, start)};
}
} // namespace air

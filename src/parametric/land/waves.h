#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <random>
#include <vector>

namespace parametric {

// What a liquid is made of, apart from its index of refraction.
struct Liquid {
    std::array<float, 3> absorb{.35f, .06f, .03f}; // share of the light lost per meter, for red, green and blue
    std::array<float, 3> deep{.004f, .02f, .025f}; // the color of a depth without end, as of a matte surface
    float density = 1000, tension = .0728f;           // kg/m^3 and N/m
};

// Small waves that the wind makes on a level surface, as a sum of straight
// ones. Those that a pixel cannot show become a Gaussian of slopes, so only
// their squares count. The spectrum is that of Elfouhaily et al., 1997, for a
// surface as wide as the wind has blown over, and its total slope that of Cox
// and Munk, 1954. Both were measured on the sea of the Earth, so for other
// liquids and other air this is a guess. How the waves are chosen comes from an
// unpublished model of a coast in three.js.
struct Waves {
    struct One { double kx, kz, slope, speed, phase; }; // slope is the greatest one, speed in radians per second
    std::vector<One> list;
    double alongRest = 0, acrossRest = 0; // slope squared of all that is shorter than these
    double x = 1, z = 0;                  // where the wind goes

    Waves() = default;
    Waves(double windX, double windZ, double fetch, double gravity, const Liquid& liquid, int count = 48, int seed = 5) {
        const double u = std::max(.5, std::hypot(windX, windZ)), g = gravity, stiff = liquid.tension / liquid.density;
        if (windX || windZ) x = windX / std::hypot(windX, windZ), z = windZ / std::hypot(windX, windZ);
        // The slowest wave is where weight and tension weigh the same.
        const double km = std::sqrt(g / stiff), cm = std::sqrt(2 * g / km);
        const auto omega = [&](double k) { return std::sqrt(g * k + stiff * k * k * k); };
        const auto speedOf = [&](double k) { return omega(k) / k; };
        const double k0 = g / (u * u), age = std::clamp(.84 * std::pow(std::tanh(std::pow(k0 * fetch / 2.2e4, .4)), -.75), .84, 5.);
        const double kp = k0 * age * age, cp = speedOf(kp), friction = std::sqrt((.8 + .065 * u) * 1e-3) * u;
        const double am = std::max(.001, .01 * (1 + (friction <= cm ? 1 : 3) * std::log(friction / cm))), ap = .006 * std::sqrt(age);
        const double peak = age < 1 ? 1.7 : 1.7 + 6 * std::log(age), narrow = .08 * (1 + 4 / (age * age * age));
        const auto curvature = [&](double k) {
            const double r = std::sqrt(k / kp) - 1, c = speedOf(k);
            const double low = std::exp(-1.25 * (kp / k) * (kp / k)) * std::pow(peak, std::exp(-r * r / (2 * narrow * narrow))) * std::exp(-age / std::sqrt(10.) * r);
            return .5 * ap * cp / c * low + .5 * am * cm / c * std::exp(-.25 * (k / km - 1) * (k / km - 1));
        };
        const auto spread = [&](double k) {
            const double c = speedOf(k);
            return std::tanh(std::log(2.) / 4 + 4 * std::pow(c / cp, 2.5) + .13 * friction / cm * std::pow(cm / c, 2.5));
        };
        const double first = std::log(.6 * kp), last = std::log(20 * km), end = std::log(2 * M_PI / .04); // waves of 4 cm and more get drawn
        double all = 0;
        for (int i = 0; i < 2000; ++i) all += curvature(std::exp(first + (i + .5) * (last - first) / 2000)) * (last - first) / 2000;
        // Cox and Munk measured from 1 m/s on. Air that hardly moves raises no
        // ripples at all, and the surface is a mirror.
        const double blows = std::clamp((std::hypot(windX, windZ) - .5) / 2, 0., 1.);
        const double scale = (.003 + 5.12e-3 * u) * blows * blows * (3 - 2 * blows) / all;
        for (int i = 0; i < 1000; ++i) {
            const double k = std::exp(end + (i + .5) * (last - end) / 1000), part = scale * curvature(k) * (last - end) / 1000, d = spread(k);
            alongRest += part * (.5 + .25 * d), acrossRest += part * (.5 - .25 * d);
        }
        // Waves of one length come from several directions, or they would cross
        // in a lattice. Each third of the spread gives one of them.
        std::mt19937 random(seed);
        const auto uniform = [&] { return double(random()) / 4294967296.; };
        const int bands = count / 3;
        for (int i = 0; i < bands; ++i) {
            const double wide = (end - first) / bands, middle = std::exp(first + (i + .5) * wide), d = spread(middle);
            const double strength = std::sqrt(2 * scale * curvature(middle) * wide / 3);
            for (int j = 0; j < 3; ++j) {
                // The share of waves that turn less than this from the wind,
                // for 1 + d cos(2 turn) between -90 and 90 degrees.
                const double wanted = (j + uniform()) / 3;
                double low = -M_PI / 2, high = M_PI / 2;
                for (int n = 0; n < 40; ++n) {
                    const double t = (low + high) / 2;
                    (.5 + (t + .5 * d * std::sin(2 * t)) / M_PI < wanted ? low : high) = t;
                }
                const double k = std::exp(first + (i + (j + uniform()) / 3) * wide), c = std::cos(low), t = std::sin(low);
                list.push_back({k * (x * c - z * t), k * (z * c + x * t), strength, omega(k), uniform() * 2 * M_PI});
            }
        }
    }
};

} // namespace parametric

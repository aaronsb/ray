#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
#include <optional>
#include "../../parametric/land/gas.h"

// A clear gas or the legacy Earth profile in three tables that field/air.glsl reads. It follows
// Hillaire, "A Scalable and Production Ready Sky and Atmosphere Rendering
// Technique" (2020), with the constants of his published code. Ozone is taken
// over the broad colors of a screen, or horizons seen from high up turn
// violet. Meters.
struct AirTables {
    using Vec = std::array<double, 3>;
    static constexpr int wide = 256, high = 64, bounce = 32; // as in air.glsl
    // Last row stores diffuse light reaching the surface through the medium.
    static constexpr size_t daylight = wide * high + bounce * bounce;
    static constexpr double legacyRadius = 6371000, top = 100000;
    double radius; // metres, same datum as airRadius in field/air.glsl
    std::optional<parametric::GasColumn> gas;
    double thick; // the density against the air of the Earth
    double haze; // lost to haze per meter at the ground
    std::vector<std::array<float, 4>> cells;

    explicit AirTables(const parametric::GasColumn& column, double radiusM = legacyRadius)
        : AirTables(0, 0, radiusM, column) {}
    explicit AirTables(double haze, double thick = 1, double radiusM = legacyRadius)
        : AirTables(haze, thick, radiusM, std::nullopt) {}
  private:
    AirTables(double haze, double thick, double radiusM, std::optional<parametric::GasColumn> column)
        : radius(radiusM), gas(column), thick(thick), haze(haze), cells(daylight + bounce) {
        const double H = std::sqrt(top * (2 * radius + top));
        for (int j = 0; j < high; ++j)
            for (int i = 0; i < wide; ++i) {
                // Rows go by the distance to the horizon and columns by the
                // distance to the top, which puts the detail near the ground.
                const double rho = H * j / (high - 1), h = rho * rho / (radius + std::sqrt(rho * rho + radius * radius));
                const double least = top - h, d = least + (rho + H - least) * i / (wide - 1), r = radius + h;
                const double mu = d > 0 ? std::clamp((H * H - rho * rho - d * d) / (2 * r * d), -1., 1.) : 1;
                Vec depth{};
                constexpr int steps = 64;
                for (int k = 0; k < steps; ++k) {
                    // Closer steps near the start, where the air is thick.
                    const double a = double(k) / steps, b = double(k + 1) / steps, t = d * (a * a + b * b) / 2;
                    const auto lost = extinction(rise(h, mu, t));
                    for (int c = 0; c < 3; ++c) depth[c] += lost[c] * d * (b * b - a * a);
                }
                for (int c = 0; c < 3; ++c) cells[size_t(j) * wide + i][c] = float(std::exp(-depth[c]));
            }
        // Light that scatters more than once: gather it over a sphere once,
        // and take all further rounds to go on in the same proportion.
        for (int j = 0; j < bounce; ++j)
            for (int i = 0; i < bounce; ++i) {
                const double h = std::max(1., top * j / (bounce - 1)), sun = 2. * i / (bounce - 1) - 1, across = std::sqrt(1 - sun * sun);
                Vec second{}, again{}, reflected{};
                constexpr int side = 8, steps = 24;
                for (int p = 0; p < side; ++p)
                    for (int q = 0; q < side; ++q) {
                        const double mu = 1 - 2 * (p + .5) / side, turn = 2 * M_PI * (q + .5) / side, flat = std::sqrt(1 - mu * mu);
                        const double toward = flat * std::cos(turn) * across + mu * sun, r = radius + h;
                        const double ground = r * r * (mu * mu - 1) + radius * radius;
                        const bool hits = mu < 0 && ground > 0;
                        const double end = hits ? -r * mu - std::sqrt(ground) : -r * mu + std::sqrt(r * r * (mu * mu - 1) + (radius + top) * (radius + top));
                        Vec left{1, 1, 1};
                        auto sunAt = [&](double t, double& up) {
                            up = std::max(0., rise(h, mu, t));
                            return std::clamp((r * sun + t * toward) / (radius + up), -1., 1.);
                        };
                        for (int k = 0; k < steps; ++k) {
                            const double a = double(k) / steps, b = double(k + 1) / steps, t = end * (a * a + b * b) / 2, dt = end * (b * b - a * a);
                            double up;
                            const double mus = sunAt(t, up);
                            const auto light = sunlight(mus, up);
                            const auto lost = extinction(up), sent = scattering(up);
                            for (int c = 0; c < 3; ++c) {
                                const double through = std::exp(-lost[c] * dt), part = left[c] * (1 - through) * sent[c] / std::max(1.e-30, lost[c]) / (side * side);
                                second[c] += part * light[c] / (4 * M_PI);
                                again[c] += part;
                                left[c] *= through;
                            }
                        }
                        if (!hits) continue;
                        double up;
                        const double mus = sunAt(end, up);
                        const auto light = sunlight(mus, up);
                        for (int c = 0; c < 3; ++c) reflected[c] += left[c] * light[c] * std::max(0., mus) * .1 / M_PI / (side * side);
                    }
                for (int c = 0; c < 3; ++c) {
                    // A volume sees both sky and ground. A patch of ground
                    // receives the reflected part via the sky only after
                    // another scattering event. In vacuum both terms vanish.
                    const double total = (second[c] + reflected[c]) / std::max(1.e-8, 1 - again[c]);
                    cells[size_t(wide) * high + j * bounce + i][c] = float(total);
                    if (j == 0) cells[daylight + i][c] = float(second[c] + again[c] * total);
                }
            }
    }

  public:
    // What the sky gives at the ground, as airDay() in air.glsl.
    double sky(double sine, int band = 1) const {
        const double x = std::clamp(.5 + .5 * sine, 0., 1.) * (bounce - 1);
        const int i = std::min(int(x), bounce - 2);
        const auto* row = &cells[daylight];
        return (1 - x + i) * row[i][band] + (x - i) * row[i + 1][band];
    }
    // Height after t meters along a ray that starts at h and climbs by mu.
    double rise(double h, double mu, double t) const {
        const double more = h * (2 * radius + h) + 2 * (radius + h) * mu * t + t * t;
        return more / (std::sqrt(radius * radius + more) + radius);
    }
    Vec scattering(double h) const {
        if (gas) {
            const double n = std::exp(-std::max(0.,h) / gas->height) / gas->height;
            return {gas->scatter[0] * n, gas->scatter[1] * n, gas->scatter[2] * n};
        }
        const double thin = thick * std::exp(-std::max(0., h) / 8000), low = thick * .9 * haze * std::exp(-std::max(0., h) / 1200);
        return {5.802e-6 * thin + low, 13.558e-6 * thin + low, 33.1e-6 * thin + low};
    }
    Vec extinction(double h) const {
        if (gas) {
            const double n = std::exp(-std::max(0.,h) / gas->height) / gas->height;
            return {gas->depth(0) * n, gas->depth(1) * n, gas->depth(2) * n};
        }
        const double ozone = thick * std::max(0., 1 - std::abs(h - 25000) / 15000), kept = thick * .1 * haze * std::exp(-std::max(0., h) / 1200);
        auto out = scattering(h);
        return {out[0] + kept + 1.9e-6 * ozone + 1e-15, out[1] + kept + 1.6e-6 * ozone + 1e-15, out[2] + kept + .17e-6 * ozone + 1e-15};
    }
    // Share of the sun that arrives at a height, or nothing behind the reference sphere.
    Vec sunlight(double mu, double h) const {
        h = std::clamp(h, 0., top);
        const double r = radius + h, rho = std::sqrt(h * (2 * radius + h)), H = std::sqrt(top * (2 * radius + top));
        if (mu < -rho / r) return {};
        const double d = -r * mu + std::sqrt(std::max(0., r * r * mu * mu + (top - h) * (2 * radius + top + h))), least = top - h;
        const double x = std::clamp((d - least) / (rho + H - least), 0., 1.) * (wide - 1), y = rho / H * (high - 1);
        const int i = std::min(int(x), wide - 2), j = std::min(int(y), high - 2);
        Vec out{};
        for (int k = 0; k < 4; ++k)
            for (int c = 0; c < 3; ++c)
                out[c] += (k & 1 ? x - i : 1 - x + i) * (k >> 1 ? y - j : 1 - y + j) * cells[size_t(j + (k >> 1)) * wide + i + (k & 1)][c];
        return out;
    }
};

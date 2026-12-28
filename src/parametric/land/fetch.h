#pragma once
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace parametric {

struct WindFetch {
    bool valid = false;
    double directFetchM = 0, fetchM = 0;
    bool directEdge = false, edge = false;
};

// Wind travels toward the given compass heading, clockwise from north.
// Sample receives east and north offsets in metres from the probe. Return
// true for liquid, false for a shore or nullopt outside the measured area.
// Trace upwind in half-cell steps. A clipped distance is a lower bound.
// At most 1 + 5 * ceil(2 * maxM / cellM) calls, including the probe itself.
template<class Sample>
WindFetch windFetch(double towardDeg, double cellM, double maxM, Sample sample) {
    constexpr double degree = 3.14159265358979323846 / 180;
    const double step = cellM * .5;
    if (!std::isfinite(towardDeg) || !std::isfinite(cellM) || !(step > 0) ||
        !(maxM > 0) || maxM / step > std::numeric_limits<int>::max()) return {};
    if (!std::optional<bool>(sample(0., 0.)).value_or(false)) return {};

    WindFetch result;
    result.valid = true;
    double sum = 0, weights = 0;
    const int steps = int(std::ceil(maxM / step));
    for (int i = -2; i <= 2; ++i) {
        const double angle = (towardDeg + 15 * i) * degree;
        const double east = -std::sin(angle), north = -std::cos(angle);
        double distance = 0;
        bool edge = true;
        for (int j = 0; j < steps; ++j) {
            distance = std::min(maxM, (j + 1) * step);
            const std::optional<bool> wet = sample(distance * east, distance * north);
            if (!wet) break;
            if (!*wet) {
                edge = false;
                break;
            }
        }
        const double weight = std::exp(-.5 * i * i);
        sum += distance * weight;
        weights += weight;
        if (edge) result.edge = true;
        if (i == 0) {
            result.directFetchM = distance;
            result.directEdge = edge;
        }
    }
    result.fetchM = sum / weights;
    return result;
}

// North-up diagnostic grid centred on the observer. The renderer can
// answer just the visited cells without computing an entire map.
struct FetchGrid {
    static constexpr int side = 320, step = 32, origin = side / 2;
    static constexpr double east(int col) { return (col - origin) * step; }
    static constexpr double north(int row) { return (origin - row) * step; }

    // East and north locate the probe relative to the grid centre in metres.
    // Sample receives integer column and row of the nearest cell centre.
    template<class Sample>
    static WindFetch measure(double towardDeg, double eastM, double northM, Sample sample) {
        const double x = origin + eastM / step, y = origin - northM / step;
        const auto wet = [&](double de, double dn) -> std::optional<bool> {
            const double u = x + de / step, v = y - dn / step;
            if (!(u >= 0 && v >= 0 && u < side - 1 && v < side - 1)) return {};
            return sample(int(std::lround(u)), int(std::lround(v)));
        };
        return windFetch(towardDeg, step, side * step * std::sqrt(2.), wet);
    }
};

} // namespace parametric

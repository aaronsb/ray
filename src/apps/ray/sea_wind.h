#pragma once

#include "place.h"
#include "../../parametric/land/fetch.h"
#include <optional>
#include <unordered_map>

// Resolve both the reported clock and the phase time together. Lakes and
// oceans without a usable shoreline anchor retain the cloud wind clock.
struct WaveClock {
    enum Source { Wind, Track, Epoch } source;
    double seconds;
    static WaveClock select(bool anchored, std::optional<double> epoch, double track, double wind) {
        if (!anchored) return {Wind, wind};
        return epoch ? WaveClock{Epoch, *epoch} : WaveClock{Track, track};
    }
    // The last packet and this frame must bracket a normal wind/track
    // advance. A snapshot or a seek supplies no playback rate. Captures
    // can step physics by 1/60 s while the wave clock advances in real time.
    double rateTo(WaveClock next, double elapsed, double physics) const {
        const double change = next.seconds - seconds;
        if (source == Epoch || source != next.source || !(change > 0.) || !(physics > 0.) ||
            !std::isfinite(change) || !(elapsed > 0.) || !std::isfinite(elapsed) ||
            std::abs(change - std::min(.1, elapsed)) > 1e-8)
            return 0.;
        return std::min(6., change / physics);
    }
    const char* name() const { return source == Epoch ? "epoch" : source == Track ? "track" : "wind"; }
    float phase(double initial, double speed) const {
        // Large signed epochs can otherwise round away the local phase.
        if (source == Epoch) {
            constexpr long double turn = 6.283185307179586476925286766559L;
            return float(std::remainder(initial - static_cast<long double>(speed) * seconds, turn));
        }
        return float(std::remainder(initial - speed * seconds, 2 * M_PI));
    }
};

// Local forcing at one point in a north-up tangent grid. The terrain samples
// are taken only when the scene opens. A moving view never resamples the grid.
struct SeaWindSample {
    using Input = parametric::PlanetSpec::SeaWind;
    using Grid = parametric::FetchGrid;
    Input request;
    parametric::WindFetch fetch;
    const char* status = "no-sea";
    Place anchor;

    // A supplied water field already accounts for blocked fetch. Reuse
    // the phase anchor without tracing the shoreline again.
    explicit SeaWindSample(const parametric::WeatherGrid& grid) {
        anchor.latitude = request.latitude = grid.latitude;
        anchor.longitude = request.longitude = grid.longitude;
        fetch.valid = true;
        status = "weather-grid";
    }

    SeaWindSample(const Input& input, const parametric::Planet& planet, bool ground) : request(input) {
        if (!ground) { status = "ground-off"; return; }
        if (planet.frozenSea()) { status = "frozen"; return; }
        if (planet.seaLevel() == parametric::Planet::none) return;
        Place center;
        center.latitude = input.latitude;
        center.longitude = input.longitude;
        const place_math::Axes axes(center);
        const auto direction = [&](double east, double north) {
            Place::Vec point;
            for (int i = 0; i < 3; ++i)
                point[i] = axes.up[i] * planet.referenceRadius() + axes.east[i] * east + axes.north[i] * north;
            return land_math::unit(point);
        };
        std::unordered_map<int, bool> visited;
        fetch = Grid::measure(input.toward, input.east, input.north, [&](int col, int row) {
            auto [it, added] = visited.emplace(row * Grid::side + col, false);
            if (added) {
                const auto up = direction(Grid::east(col), Grid::north(row));
                it->second = planet.height(up, Grid::step * .5) <= planet.seaLevel();
            }
            return it->second;
        });
        if (!fetch.valid) { status = visited.empty() ? "outside" : "dry"; return; }
        status = "applied";
        anchor = center;
        anchor.height = planet.seaLevel();
        if (input.east || input.north) {
            const auto up = direction(input.east, input.north);
            anchor.latitude = parametric::globe::latitude(up) / place_math::degree;
            anchor.longitude = parametric::globe::longitude(up) / place_math::degree;
        }
    }

    // Rotate from east/south at the anchor to the scene's x/z axes. This is
    // the inverse of onSurface() in lakes.glsl for a tangent vector. At the
    // exact antipode the transport is ambiguous and the anchor is out of view.
    struct Turn {
        double x = 1, z = 0;
        double dx = 0, dz = 0;
        std::array<double, 2> apply(double east, double south) const {
            return {x * east - z * south, z * east + x * south};
        }
        // lakeSlope adds k dot (point - origin). The two offsets cancel at
        // the anchor regardless of which frames the camera passed through.
        double phaseAtOrigin(const std::array<double, 2>& k, double phase) const {
            return phase + k[0] * dx + k[1] * dz;
        }
    };
    Turn turn(const LandFrame& frame, QVector3D origin) const {
        const place_math::Axes axes(anchor);
        const double pole = 1 + land_math::dot(frame.axis[1], axes.up);
        if (pole < 1.e-10) return {};
        const double bend = land_math::dot(frame.axis[1], axes.east) / pole;
        const auto part = [&](int k) {
            return land_math::dot(frame.axis[k], axes.east) - bend * land_math::dot(frame.axis[k], axes.up);
        };
        const double x = part(0), z = part(2), length = std::hypot(x, z);
        const double radius = frame.radius + anchor.height;
        return {x / length, z / length,
                origin.x() - radius * land_math::dot(frame.axis[0], axes.up),
                origin.z() - radius * land_math::dot(frame.axis[2], axes.up)};
    }
};

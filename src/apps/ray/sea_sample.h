#pragma once

#include "sea_wind.h"
#include <QJsonObject>
#include <vector>

// The CPU copy of binding 39 in field/lakes.glsl. Keep the clock and
// tangent frame used to encode it. A site query never advances or rebases
// waves, re-generates their spectrum or waits for a GPU readback.
struct SeaPacket {
    static constexpr size_t mostWaves = 48, seaAt = 8 + 8*12;
    static constexpr size_t modesAt = seaAt + 20, seaModesAt = modesAt + 4*mostWaves;
    static constexpr size_t wordCount = seaModesAt + 4*mostWaves;
    std::vector<float> words;
    LandFrame frame;
    WaveClock clock{WaveClock::Wind,0};

    struct Surface { double height; LandFrame::Vec slope; };

    // Gaussian footprint in metres. A point survey uses sigma = 0.
    // Sampling reads already packed phases, even when time is paused.
    std::optional<Surface> resolved(const LandFrame::Vec& direction, double sigma) const {
        if (words.size() != wordCount || !(sigma >= 0) || !std::isfinite(sigma)) return {};
        const float count = words[seaAt+18];
        if (!(count >= 0 && count <= mostWaves && std::floor(count) == count)) return {};
        if (count == 0 && (words[seaAt+16] > 0 || words[seaAt+17] > 0)) return {};
        const auto up = frame.turned(direction);
        if (up.y() <= 0) return {};
        const double r = frame.radius + words[seaAt+11];
        const auto p = frame.toScene({r*direction[0],r*direction[1],r*direction[2]});
        const float x = p.x()-words[6], z = p.z()-words[7];
        double height = 0, sx = 0, sz = 0;
        // lakeSlope at full resolution sums s cos(phase) along k. Its
        // zero-mean primitive has amplitude s/|k|. Preserve the packet's
        // float coordinates and phase before summing in double.
        for (int i = 0; i < int(count); ++i) {
            const float* w = words.data()+seaModesAt+4*i;
            const double k = std::hypot(w[0],w[1]);
            if (!(k > 0)) return {};
            const double phase = w[0]*x + w[1]*z + w[3], amplitude = w[2]/k * std::exp(-.5*(k*sigma)*(k*sigma));
            height += amplitude*std::sin(phase);
            const double scale = amplitude*std::cos(phase);
            sx += scale*w[0];
            sz += scale*w[1];
        }
        // Rotate the gradient into the local tangent plane as in onSurface()
        // in lakes.glsl, then express it in the world frame.
        const double along = sx*up.x()+sz*up.z(), bend = along/(1.+up.y());
        Surface out{height,{}};
        if (!std::isfinite(height)) return {};
        for (int j = 0; j < 3; ++j) {
            out.slope[j] = (sx-bend*up.x())*frame.axis[0][j] - along*frame.axis[1][j] +
                           (sz-bend*up.z())*frame.axis[2][j];
            if (!std::isfinite(out.slope[j])) return {};
        }
        return out;
    }

    static QJsonObject unavailable(const char* status, const char* reason) {
        return {{"method","resolved-sea-modes/1"}, {"status",status}, {"validity",reason}};
    }

    QJsonObject sample(const place_math::Axes& axes, double seaLevel, const parametric::Planet::Water& water,
                       bool frozen, bool active) const {
        if (water.wet() && water.level != seaLevel)
            return unavailable("unsupported","The point is in a lake. Only sea modes are sampled.");
        if (seaLevel == parametric::Planet::none)
            return unavailable("absent","No sea is present.");
        if (!water.wet()) return unavailable("dry","The point is above the mean sea level at the terrain filter.");
        if (frozen) return unavailable("frozen","This solid surface has no sea waves.");
        if (!active || words.size() != wordCount)
            return unavailable("unresolved","No current liquid sea packet.");
        const float count = words[seaAt+18];
        if (!(count >= 0 && count <= mostWaves && std::floor(count) == count))
            return unavailable("unresolved","Invalid wave count.");
        QJsonObject out{{"method","resolved-sea-modes/1"},{"clock",clock.name()},{"seconds",clock.seconds},{"count",int(count)}};
        if (count == 0 && (words[seaAt+16] > 0 || words[seaAt+17] > 0)) {
            out["status"] = "unresolved";
            out["validity"] = "Only slope variance is available. There are no resolved phases.";
            return out;
        }
        if (frame.turned(axes.up).y() <= 0) return unavailable("unsupported","The point lies outside the packet's local hemisphere.");
        const auto point = resolved(axes.up,0);
        if (!point) return unavailable("unresolved","Invalid wave sample.");
        const double height = point->height, east = land_math::dot(point->slope, axes.east),
                     north = land_math::dot(point->slope, axes.north);
        out["status"] = "available";
        out["heightM"] = height;
        out["slopeEast"] = east;
        out["slopeNorth"] = north;
        out["validity"] = "Height relative to mean sea level in metres and dimensionless slopes from the latest submitted modes. Excludes unresolved variance and pixel filtering. Collision hulls filter this field by size. The visible geometry stays at mean level.";
        return out;
    }
};

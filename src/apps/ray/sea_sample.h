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
        const auto up = frame.turned(axes.up);
        if (up.y() <= 0) return unavailable("unsupported","The point lies outside the packet's local hemisphere.");
        const double r = frame.radius + words[seaAt+11];
        const auto p = frame.toScene({r*axes.up[0],r*axes.up[1],r*axes.up[2]});
        const float x = p.x()-words[6], z = p.z()-words[7];
        double height = 0, sx = 0, sz = 0;
        // lakeSlope at full resolution sums s cos(phase) along k. Its
        // zero-mean primitive has amplitude s/|k|. Preserve the packet's
        // float coordinates and phase before summing in double.
        for (int i = 0; i < int(count); ++i) {
            const float* w = words.data()+seaModesAt+4*i;
            const double k = std::hypot(w[0],w[1]);
            if (!(k > 0)) return unavailable("unresolved","Invalid wave number.");
            const double phase = w[0]*x + w[1]*z + w[3], amplitude = w[2]/k;
            height += amplitude*std::sin(phase);
            const double scale = amplitude*std::cos(phase);
            sx += scale*w[0];
            sz += scale*w[1];
        }
        // onSurface() in lakes.glsl, projected onto geographic tangents.
        const double bend = (sx*up.x()+sz*up.z())/(1.+up.y());
        const auto slope = [&](const auto& axis) {
            const auto v = frame.turned(axis);
            return sx*v.x()+sz*v.z()-bend*v.y();
        };
        const double east = slope(axes.east), north = slope(axes.north);
        if (!std::isfinite(height) || !std::isfinite(east) || !std::isfinite(north))
            return unavailable("unresolved","Non-finite wave sample.");
        out["status"] = "available";
        out["heightM"] = height;
        out["slopeEast"] = east;
        out["slopeNorth"] = north;
        out["validity"] = "Height relative to mean sea level in metres and dimensionless slopes from the latest submitted modes. Excludes unresolved variance and pixel filtering. No displacement of geometry or forcing of floating bodies.";
        return out;
    }
};

#pragma once

#include "sea_wind.h"
#include "../../parametric/land/waves.h"
#include <QJsonObject>
#include <cstdint>
#include <cstring>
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
    WaveClock clock{WaveClock::Wind,0}, lakeClock{WaveClock::Wind,0};

    struct Surface {
        double height;
        LandFrame::Vec slope;
        std::optional<double> normalSpeed{}; // metres per wave-clock second, no current inferred
    };

    struct Modes { size_t start, count; float level; bool variance; };
    std::optional<Modes> modes(int lake) const {
        if (words.size() != wordCount) return {};
        if (lake >= 0) {
            // The first two words in binding 39 are uints. Lakes share the
            // first spectrum but have distinct radial levels.
            uint32_t lakes, count;
            std::memcpy(&lakes, words.data(), sizeof lakes);
            std::memcpy(&count, words.data()+1, sizeof count);
            if (lakes > 8 || uint32_t(lake) >= lakes || count > mostWaves) return {};
            return Modes{modesAt,count,words[8+12*lake+11],words[4] > 0 || words[5] > 0};
        }
        const float count = words[seaAt+18];
        if (!(count >= 0 && count <= mostWaves && std::floor(count) == count)) return {};
        return Modes{seaModesAt,size_t(count),words[seaAt+11],words[seaAt+16] > 0 || words[seaAt+17] > 0};
    }

    // Gaussian footprint in metres. A point survey uses sigma = 0.
    // Sampling reads already packed phases, even when time is paused.
    std::optional<Surface> resolved(const LandFrame::Vec& direction, double sigma, int lake = -1,
                                    const parametric::Waves* spectrum = nullptr) const {
        const auto set = modes(lake);
        if (!set || (!set->count && set->variance) || !(sigma >= 0) || !std::isfinite(sigma)) return {};
        const auto up = frame.turned(direction);
        if (up.y() <= 0) return {};
        const double r = frame.radius + set->level;
        const auto p = frame.toScene({r*direction[0],r*direction[1],r*direction[2]});
        const float x = p.x()-words[6], z = p.z()-words[7];
        const bool motion = spectrum && set->count && spectrum->list.size() == set->count;
        double height = 0, sx = 0, sz = 0, rise = 0;
        // lakeSlope at full resolution sums s cos(phase) along k. Its
        // zero-mean primitive has amplitude s/|k|. Preserve the packet's
        // float coordinates and phase before summing in double.
        for (size_t i = 0; i < set->count; ++i) {
            const float* w = words.data()+set->start+4*i;
            const double k = std::hypot(w[0],w[1]);
            if (!(k > 0)) return {};
            const double phase = w[0]*x + w[1]*z + w[3], amplitude = w[2]/k * std::exp(-.5*(k*sigma)*(k*sigma));
            height += amplitude*std::sin(phase);
            const double scale = amplitude*std::cos(phase);
            sx += scale*w[0];
            sz += scale*w[1];
            // The packet's phase is k·x − ωt. Differentiate at fixed x
            // with the same footprint, never across two moving hull poses.
            if (motion) rise -= scale*spectrum->list[i].speed;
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
        if (motion && std::isfinite(rise))
            out.normalSpeed = rise / std::sqrt(1. + sx*sx + sz*sz);
        return out;
    }

    static const char* method(int lake) { return lake >= 0 ? "resolved-lake-modes/1" : "resolved-sea-modes/1"; }

    static QJsonObject unavailable(const char* status, const char* reason, int lake = -1) {
        QJsonObject out{{"method",method(lake)},{"status",status},{"validity",reason}};
        if (lake >= 0) out["lakeIndex"] = lake;
        return out;
    }

    QJsonObject sample(const place_math::Axes& axes, double seaLevel, const parametric::Planet::Water& water,
                       bool frozen, bool active, int lake = -1) const {
        QJsonObject out{{"method",method(lake)}};
        if (lake >= 0) out["lakeIndex"] = lake;
        if (lake < 0 && water.wet() && water.level != seaLevel)
            return unavailable("unsupported","No matching bounded liquid surface.",lake);
        if (lake < 0 && seaLevel == parametric::Planet::none)
            return unavailable("absent","No sea is present.",lake);
        if (!water.wet()) return unavailable("dry","The point is above mean level at the terrain filter.",lake);
        if (lake < 0 && frozen) return unavailable("frozen","This solid surface has no sea waves.",lake);
        const auto set = modes(lake);
        if ((lake < 0 && !active) || !set || set->level != float(water.level))
            return unavailable("unresolved","No matching liquid packet.",lake);
        const auto time = lake < 0 ? clock : lakeClock;
        out["clock"] = time.name();
        out["seconds"] = time.seconds;
        out["count"] = int(set->count);
        if (set->count == 0 && set->variance) {
            out["status"] = "unresolved";
            out["validity"] = "Only slope variance is available. There are no resolved phases.";
            return out;
        }
        if (frame.turned(axes.up).y() <= 0) return unavailable("unsupported","The point lies outside the packet's local hemisphere.",lake);
        const auto point = resolved(axes.up,0,lake);
        if (!point) return unavailable("unresolved","Invalid wave sample.",lake);
        const double height = point->height, east = land_math::dot(point->slope, axes.east),
                     north = land_math::dot(point->slope, axes.north);
        out["status"] = "available";
        out["heightM"] = height;
        out["slopeEast"] = east;
        out["slopeNorth"] = north;
        out["validity"] = "Height relative to mean liquid level in metres and dimensionless slopes from the latest submitted modes. Excludes unresolved variance and pixel filtering. Collision hulls filter this field by size. The visible geometry stays at mean level.";
        return out;
    }
};

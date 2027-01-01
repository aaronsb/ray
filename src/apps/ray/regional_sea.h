#pragma once

#include "sea_sample.h"

// Render Hydros energy with a bounded set of independent travelling modes.
// Each grid point owns a fixed set of frequencies and phases. Crossing a cell
// changes the weights, never the phases of the shared modes.
class RegionalSea {
    using Grid = parametric::WeatherGrid;
    using Waves = parametric::Waves;
    using Vec = LandFrame::Vec;
    using Pair = std::array<double,2>;
    static constexpr int budget = SeaPacket::mostWaves / 4;
    static constexpr int bands = budget - 2; // one split at 2 m, one swell
    static_assert(bands >= 1);
    struct Station {
        int index = -1;
        Vec east{}, south{};
        Waves waves;
    };
    // The two rows and two columns in the stencil have distinct parities,
    // including at the longitude wrap. A material change resets the cache.
    std::array<Station,4> cache;
    static Pair tangent(const Grid::Row& row, int at, const Vec& east, const Vec& south) {
        Vec v{row[at],row[at+1],row[at+2]};
        return {land_math::dot(east,v),land_math::dot(south,v)};
    }
    // Adjacent frequencies share a mode. Match both height variance
    // sum(slope^2/k^2) and slope variance sum(slope^2). Keep the 2 m
    // boundary used by Waves::statistics and the renderer explicit.
    static void compact(Waves& spectrum, uint32_t seed, double gravity, const parametric::Liquid& fluid) {
        auto& modes = spectrum.list;
        const int count = int(modes.size());
        if (count <= bands) return;
        std::mt19937 draw(seed);
        int used = 0;
        for (int i = 0; i < count;) {
            const int group = i*bands/count;
            const int end = ((group+1)*count+bands-1)/bands;
            const auto longWave = [](const auto& w) { return std::hypot(w.kx,w.kz) < M_PI; };
            const bool low = longWave(modes[i]);
            double slope = 0, height = 0;
            const int first = i;
            do {
                const auto& w = modes[i++];
                slope += w.slope*w.slope;
                height += w.slope*w.slope/(w.kx*w.kx+w.kz*w.kz);
            } while (i < end && longWave(modes[i]) == low);
            if (!(height > 0)) continue;
            const double k = std::sqrt(slope/height);
            const auto& direction = modes[first + draw() % (i-first)];
            const double scale = k/std::hypot(direction.kx,direction.kz);
            const double omega = std::sqrt(gravity*k + fluid.tension/fluid.density*k*k*k);
            modes[used++] = {direction.kx*scale,direction.kz*scale,std::sqrt(slope),omega,direction.phase};
        }
        modes.resize(used);
    }
    static Station build(const Grid& grid, int index, double fetch, double gravity, const parametric::Liquid& fluid) {
        const auto& a = grid.rows[index];
        const place_math::Axes axes(Place{"", (index/128-32)*180./64, (index%128)*180./64});
        Station s{index,axes.east,{-axes.north[0],-axes.north[1],-axes.north[2]},{}};
        const auto current = tangent(a,7,s.east,s.south);
        const auto flux = tangent(a,10,s.east,s.south);
        auto wind = tangent(a,4,s.east,s.south);
        for (int j=0; j<2; ++j) wind[j] = grid.surfaceWind*wind[j]-current[j];
        // Mix the climate seed with station identity, independent of tick,
        // camera and cache order. Archived snapshots used the index alone.
        const uint32_t seed = uint32_t(index) ^ (grid.seed.value_or(0) * 0x9e3779b9u);
        auto& w = s.waves;
        w = Waves(wind[0],wind[1],fetch,gravity,fluid,SeaPacket::mostWaves-1,seed);
        const double rms = w.statistics().heightRmsM;
        const double target = grid.heightPerSqrtEnergy * std::sqrt(a[13]) / 4;
        if (target == 0) {
            w.list.clear();
            w.alongRest = w.acrossRest = 0;
        } else if (rms > 0) {
            for (auto& mode : w.list) mode.slope *= target / rms;
            compact(w,seed,gravity,fluid);
        } else {
            // Stored wind-sea energy can survive a calm instantaneous wind.
            const double k = 4*M_PI/grid.swellLengthM;
            w.list = {{k*w.x,k*w.z,std::sqrt(2.)*k*target,std::sqrt(gravity*k),0}};
        }
        if (a[14] > 0) {
            const double k = 2*M_PI/grid.swellLengthM, length = std::hypot(flux[0],flux[1]);
            const double x = length ? flux[0]/length : w.x, z = length ? flux[1]/length : w.z;
            const double swell = grid.heightPerSqrtEnergy * std::sqrt(a[14]) / 4;
            w.list.push_back({k*x,k*z,std::sqrt(2.)*k*swell,std::sqrt(gravity*k),0});
        }
        for (auto& mode : w.list) mode.speed += mode.kx*current[0]+mode.kz*current[1];
        return s;
    }

public:
    void resolve(const Grid& grid, double fetch, double gravity, const parametric::Liquid& fluid,
                 const LandFrame& frame, const Vec& up, QVector3D origin, Waves& out) {
        using land_math::dot;
        out.list.clear();
        out.list.reserve(SeaPacket::mostWaves);
        out.alongRest = out.acrossRest = 0;
        auto stencil = Grid::stencil(up);
        // The longitude samples of either pole represent a single station.
        // Never mix independently seeded copies of that same spectrum.
        for (int j : {0,2}) {
            const int row = stencil[j].index / 128;
            if (row == 0 || row == 64) {
                stencil[j].index = row * 128;
                stencil[j].weight += stencil[j+1].weight;
                stencil[j+1].weight = 0;
            }
        }
        double wet = 0;
        for (auto [i,w] : stencil) wet += w * grid.rows[i][15];
        out.x = 1;
        out.z = 0;
        if (!(wet > 0)) return;
        const auto center = frame.toScene({frame.radius*up[0],frame.radius*up[1],frame.radius*up[2]});
        double windX = 0, windZ = 0;
        for (auto [i,w] : stencil) {
            if (w <= 0 || grid.rows[i][15] <= 0) continue;
            auto& source = cache[(i/128%2)*2 + i%2];
            if (source.index != i) source = build(grid,i,fetch,gravity,fluid);
            const auto& waves = source.waves;
            // Energy is extensive over wet area. Taper toward dry land below
            // the provider's half-wet threshold instead of switching off.
            const double weight = w/std::max(.5,wet);
            const auto axis = [&](const Vec& axis, double x, double z) {
                return x*dot(axis,source.east)+z*dot(axis,source.south);
            };
            windX += weight*axis(frame.axis[0],waves.x,waves.z);
            windZ += weight*axis(frame.axis[2],waves.x,waves.z);
            out.alongRest += weight*waves.alongRest;
            out.acrossRest += weight*waves.acrossRest;
            const double amplitude = std::sqrt(weight);
            for (const auto& wave : waves.list) {
                // Evaluate the station's plane wave at the sub-observer
                // point in double precision, then express it relative to
                // Ray's moving origin. Keep wavelength invariant on rebase.
                double x = axis(frame.axis[0],wave.kx,wave.kz);
                double z = axis(frame.axis[2],wave.kx,wave.kz);
                const double k = std::hypot(wave.kx,wave.kz), length = std::hypot(x,z);
                if (length > 1e-12) x *= k/length, z *= k/length;
                else x = k, z = 0;
                const double phase = wave.phase + frame.radius*axis(up,wave.kx,wave.kz)
                    + x*(origin.x()-center.x()) + z*(origin.z()-center.z());
                out.list.push_back({x,z,wave.slope*amplitude,wave.speed,phase});
            }
        }
        if (const auto speed = std::hypot(windX,windZ); speed > 1.e-9)
            out.x = windX/speed, out.z = windZ/speed;
    }
};

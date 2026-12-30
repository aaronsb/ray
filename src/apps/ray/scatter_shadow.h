#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

// The outer directional map uses only the pages the viewer has already
// selected. Keep its texel scale fixed on ascent and across page arrivals.
namespace scatter_shadow {
constexpr int side = 2048;
constexpr float cell = 32, radius = side*cell/2, margin = 512;
constexpr int topStand = 9;

// Only enlarge the grids if both fit after leaving room for scene growth.
// Compare against remaining bytes so even a shrinking budget is safe.
inline bool fits(uint64_t budget, uint64_t used, uint64_t reserve, uint64_t display, uint64_t staging) {
    const auto room = budget - std::min(budget, used);
    return room >= reserve && room-reserve >= display && room-reserve-display >= staging;
}

struct Coverage {
    float edge = radius, closest = 1e30f;
    static bool includes(int level, float aside) {
        return level > 0 && level <= topStand && aside < radius+margin;
    }
    void page(int level, float away, float aside, bool casts) {
        if (level > topStand) edge = std::min(edge,aside);
        else if (casts && includes(level,aside)) closest = std::min(closest,away);
    }
    float ready(float inner) const {
        // Leave several texels around the supported region for splat support
        // and filtering. A resolved empty page is still a valid opening.
        const float reach = edge-margin;
        return reach > std::max(inner,600.f) && closest < edge ? reach : 0.f;
    }
};

// Only a leaf with a live small-instance slot draws its own low cover.
// A reduced field page can own that cover when the slot is gone.
inline uint32_t standingCount(uint32_t trees, uint32_t plants, uint32_t smallCapacity, bool layered, int slot) {
    return layered && slot >= 0 ? std::min(plants, trees + smallCapacity) : trees;
}

// Both grids retain 24 bits for the mean. The outer one trades millimetres
// for range. Square-root coding keeps narrow and broad spreads distinct.
// Keep the two inverse operations in scatter_shadow.glsl in sync.
inline uint32_t pack(double mean, float spread, bool wide) {
    const double units = wide ? 128. : 1024.;
    const float code = wide ? std::round(4.f*std::sqrt(spread)) : 2.f*spread;
    return uint32_t(std::clamp(mean*units+8388608.,0.,16777215.)) |
           uint32_t(std::clamp(code,1.f,255.f)) << 24;
}

// Blurring optical depth and then exponentiating darkens gaps between
// unresolved, opaque clumps. Use the first two terms of the integrated
// Gaussian opacity (t - t²/4), with a logarithmic tail at large t.
// Apply only the extra correction due to filtering.
inline float clumped(float peak, float determinant, float filtered) {
    const float ratio = std::sqrt(std::clamp(determinant/filtered,1.e-8f,1.f));
    const float t = .75f*peak/ratio;
    if (t < .001f) return peak;
    const float resolved = 2.f*std::log1p(.5f*t)/t;
    return peak*(resolved+(1.f-resolved)*ratio);
}
}

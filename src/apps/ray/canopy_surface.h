#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

// Linear leaf colour and one-sided area per square metre. The last
// side*side uvec2 entries of the optional wide map, see landscape.glsl.
namespace canopy_surface {
constexpr int side = 512;
constexpr float step = 32;
constexpr size_t bytes = side * side * 8;
using RGB = std::array<float,3>;
// The same pair of optical error bands is stored on unlit and
// density-tagged splats. Sheets and low vegetation never enter this map.
inline unsigned spectrum(float spread) {
    if (spread < 0) return unsigned(-spread) & 63;
    if (spread >= 2 && spread < 3) return unsigned((spread-2)*128) & 63;
    return 0;
}
struct Grid {
    struct Cell { RGB energy{}; float mass=0, rough=0, broad=0, fine=0; };
    std::vector<Cell> cells = std::vector<Cell>(side*side);
    float x, z;
    Grid(float cx,float cz) : x(std::floor(cx/step)-side/2+.5f), z(std::floor(cz/step)-side/2+.5f) {}

    // A linear tent for individual crowns. Spread broad regional surveys
    // over their footprint. Integer radii preserve mass at any cell phase.
    void add(float px,float pz,float area,float sigma,RGB rgb, float roughness, unsigned bands) {
        const float u=px/step-x, v=pz/step-z;
        const int r=int(std::clamp(std::round(2.45f*sigma/step),1.f,16.f));
        if (!(area>0 && u>-r && u<side+r && v>-r && v<side+r)) return;
        const int i=int(std::floor(u)), j=int(std::floor(v));
        const float scale=area/(step*step*r*r);
        for (int b=std::max(0,j+1-r); b<=std::min(side-1,j+r); ++b)
            for (int a=std::max(0,i+1-r); a<=std::min(side-1,i+r); ++a) {
                const float w=scale*(1-std::abs(u-a)/r)*(1-std::abs(v-b)/r);
                auto& c=cells[b*side+a];
                c.mass+=w;
                c.rough+=w*roughness*roughness;
                c.broad+=w*(bands & 7);
                c.fine+=w*(bands >> 3);
                for (int k=0;k<3;++k) c.energy[k]+=w*rgb[k];
            }
    }
    void pack(uint32_t* out) const {
        for (const auto& c:cells) {
            // Retain the full 17-bit area (64 m²/m² is 65536).
            // The spare bytes carry RMS roughness and two linear gains.
            uint32_t area=uint32_t(std::lround(1024*std::min(c.mass,64.f)));
            if (!area) { *out++=0; *out++=0; continue; }
            const auto channel=[&](float v) {
                return uint32_t(std::lround(255*std::sqrt(std::clamp(v/c.mass,0.f,1.f))));
            };
            const auto gain=[&](float v) {
                return uint32_t(std::lround(127*std::clamp(v/(7*c.mass),0.f,1.f)));
            };
            *out++=channel(c.energy[0]) | channel(c.energy[1])<<8 |
                   channel(c.energy[2])<<16 | channel(c.rough)<<24;
            *out++=area | gain(c.broad)<<17 | gain(c.fine)<<24;
        }
    }
};
}

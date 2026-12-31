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
struct Grid {
    struct Cell { RGB energy{}; float mass=0; };
    std::vector<Cell> cells = std::vector<Cell>(side*side);
    float x, z;
    Grid(float cx,float cz) : x(std::floor(cx/step)-side/2+.5f), z(std::floor(cz/step)-side/2+.5f) {}

    // A linear tent for individual crowns. Spread broad regional surveys
    // over their footprint. Integer radii preserve mass at any cell phase.
    void add(float px,float pz,float area,float sigma,RGB rgb) {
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
                for (int k=0;k<3;++k) c.energy[k]+=w*rgb[k];
            }
    }
    void pack(uint32_t* out) const {
        for (const auto& c:cells) {
            uint32_t color=0;
            if (c.mass>0)
                for (int k=0;k<3;++k)
                    color |= uint32_t(std::lround(255*std::sqrt(std::clamp(c.energy[k]/c.mass,0.f,1.f))))<<(8*k);
            *out++=color;
            *out++=uint32_t(std::lround(1024*std::min(c.mass,64.f)));
        }
    }
};
}

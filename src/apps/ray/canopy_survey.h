#pragma once
#include "region_cache.h"
#include "splat_levels.h"
#include "../../parametric/land/rules.h"

namespace canopy_survey {

// The provider samples the same 16 m planting plots as a detailed page.
// Resample their geometry statistics over the displayed terrain. A level
// two page retains individual crowns. Beyond it, each Gaussian represents
// a footprint with the local slope and an area-weighted choice of material.
// None of these representatives own an entity or enter the placement cache.
template<class Crowns, class Sketches>
uint32_t reduce(const RegionCache::Survey& plots, const parametric::Planet::Ground& ground, double sea,
                const std::vector<uint32_t>& models, const Crowns& crowns, const Sketches& sketches,
                std::map<uint32_t,std::vector<SplatLevels::Piece>>& pieces) {
    const auto& tile = ground.tile;
    const bool single = tile.level == 2;
    constexpr int step = 2;
    const double width = step * tile.cell();
    const double multiplicity = width * width / (16 * 16);
    using namespace parametric::rules;
    Random rng{tupleHash({tile.face,tile.level,tile.x,tile.z,18})};
    uint32_t count = 0;
    const auto point = [&](int i, int j) {
        const auto& p = ground.point[j * 65 + i];
        return QVector3D(p[0],p[1],p[2]);
    };
    // Stochastic bilinear interpolation keeps real empty samples and avoids
    // an 8-by-8 staircase at the edge of a stand.
    auto choose = [&](double x) { return std::clamp(int(std::floor(x/8 - .5 + rng.uniform())),0,7); };
    const auto append = [&](int i, int j, double x, double z, const auto& roots) {
        const auto hit = ground.contact(x,z);
        if (hit.height <= sea) return;
        const QVector3D at(hit.point[0],hit.point[1],hit.point[2]);
        const auto up = QVector3D(ground.origin[0]+hit.point[0],ground.origin[1]+hit.point[1],
                                  ground.origin[2]+hit.point[2]).normalized();
        const auto e = point(i+step,j)-point(i,j), f = point(i,j+step)-point(i,j);
        double area = 0, mean = 0, second = 0, lateral = 0;
        uint32_t material = 0;
        for (const auto& root : roots) {
            const auto mesh = models[root.model];
            const auto& crown = crowns[mesh];
            const auto& sketch = sketches[mesh][1];
            if (sketch.empty() || crown.area <= 0) continue;
            const double scale = root.scale, square = scale*scale;
            const double weight = crown.area*square;
            area += weight;
            if (rng.uniform()*area < weight)
                material = std::max_element(sketch.begin(),sketch.end(),
                    [](const auto& a,const auto& b){return a.area<b.area;})->material;
            mean += weight*scale*crown.x[1];
            second += weight*square*(crown.xx[1]+crown.x[1]*crown.x[1]);
            lateral += weight*square*.5*(crown.xx[0]+crown.xx[2]);
        }
        if (area <= 0) return;
        mean /= area;
        lateral /= area;
        const double vertical = std::max(.01, second/area - mean*mean);
        SplatLevels::Piece p;
        p.at = at + up*float(mean);
        p.area = area * (single ? 1. : multiplicity);
        for (int a=0,k=0; a<3; ++a) for (int b=a; b<3; ++b,++k) {
            p.cov[k] = (a==b ? lateral : 0.) + (vertical-lateral)*up[a]*up[b];
            if (!single) p.cov[k] += .46*.46*(e[a]*e[b]+f[a]*f[b]);
        }
        for (int k : {0,3,5}) p.facing[k] = p.area/3;
        pieces[material].push_back(p);
        ++count;
    };
    for (int j=0; j<64; j+=step) for (int i=0; i<64; i+=step) {
        if (single) {
            // This footprint is one 16 m plot. Keep each root at its
            // own offset. Merging neighbours first loses silhouettes
            // because opacity saturates as projected areas overlap.
            // The provider samples the centre plot of each 4x4 block.
            // Translate copies periodically inside the other plots to
            // avoid rows of repeated silhouettes on the hillside.
            const bool measured = i%8 == 4 && j%8 == 4;
            const int col = measured ? i/8 : choose(i+1.);
            const int row = measured ? j/8 : choose(j+1.);
            const double dx = measured ? 0. : rng.uniform(0,width);
            const double dz = measured ? 0. : rng.uniform(0,width);
            for (const auto& root : plots[8*row+col]) {
                const double x = std::fmod(root.x-col*width+dx, width);
                const double z = std::fmod(root.z-row*width+dz, width);
                append(i, j, i*tile.cell()+x, j*tile.cell()+z, std::array{root});
            }
        } else {
            const double x = i + step*rng.uniform(.12,.88), z = j + step*rng.uniform(.12,.88);
            const int col = choose(x), row = choose(z);
            const auto& plot = plots[8*row+col];
            if (!plot.empty()) append(i, j, x*tile.cell(), z*tile.cell(), plot);
        }
    }
    return count;
}
}

#pragma once
#include "region_cache.h"
#include "splat_levels.h"
#include "../../parametric/land/rules.h"

namespace canopy_survey {

// A single material and covariance can stretch the lower, narrow part of
// a model over a separate upper mass. Fit at most two axial distributions
// to the existing material sketches once per model on the page. The frame
// averages over root rotation, hence the mean of the two lateral variances.
struct Band {
    double area = 0, height = 0, vertical = 0, lateral = 0;
    uint32_t material = 0;
};
struct Profile {
    std::array<Band,2> bands{};
    bool split() const { return bands[1].area > 0; }
};

template<class Crown>
Profile profile(const Crown& c, const std::vector<SplatLevels::Splat>& sketch) {
    // Reserve the second piece for slender silhouettes (over 8:1).
    if (sketch.size()<2 || c.xx[1] <= 32*(c.xx[0]+c.xx[2])) return {};
    Profile result;
    double largest[2]{};
    for (const auto& g : sketch) {
        const int k = g.at[1] > c.x[1];
        auto& b = result.bands[k];
        const double a = g.area, h = g.at[1], x = g.at[0], z = g.at[2];
        b.area += a;
        b.height += a*h;
        b.vertical += a*(g.shape[3]+h*h);
        b.lateral += .5*a*(g.shape[0]+g.shape[5]+x*x+z*z);
        if (a > largest[k]) { largest[k] = a; b.material = g.material; }
    }
    const double sum = result.bands[0].area + result.bands[1].area;
    for (auto& b : result.bands) {
        if (b.area <= .05*sum) return {};
        b.height /= b.area;
        b.vertical = std::max(0., b.vertical/b.area - b.height*b.height);
        b.lateral /= b.area;
        b.area /= sum;
    }
    const auto& [low,high] = result.bands;
    if (high.height-low.height < std::sqrt(low.vertical+high.vertical)) return {};
    return result;
}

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
    std::vector<Profile> profiles;
    profiles.reserve(models.size());
    for (auto m : models) profiles.push_back(profile(crowns[m], sketches[m][1]));
    // Keep a 16 m sample through the first stand page. The old jump
    // from individual crowns to a 32 m footprint with sigma 14.7 m
    // erased even large gaps. Widen groups gradually as they recede.
    const int step = !single && tile.level <= 4 ? 1 : 2;
    const double sigma = tile.level == 3 ? .20 : tile.level == 4 ? .28 :
                         tile.level == 5 ? .36 : .46;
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
        const auto put = [&](uint32_t material, double area, double mean, double vertical, double lateral) {
            SplatLevels::Piece p;
            p.at = at + up*float(mean);
            p.area = area * (single ? 1. : multiplicity);
            for (int a=0,k=0; a<3; ++a) for (int b=a; b<3; ++b,++k) {
                p.cov[k] = (a==b ? lateral : 0.) + (vertical-lateral)*up[a]*up[b];
                if (!single) p.cov[k] += sigma*sigma*(e[a]*e[b]+f[a]*f[b]);
            }
            for (int k : {0,3,5}) p.facing[k] = p.area/3;
            pieces[material].push_back(p);
        };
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
            // Keep the same one draw per accepted root, including on
            // single-root pages. Later placements depend on this sequence.
            const double draw = rng.uniform()*area;
            const auto& shape = profiles[root.model];
            if (single && shape.split()) {
                for (const auto& band : shape.bands)
                    put(band.material, weight*band.area, scale*band.height,
                        square*band.vertical, square*band.lateral);
                ++count; // roots, independent of their representation
                return;
            }
            if (draw < weight) {
                if (shape.split())
                    material = shape.bands[draw >= weight*shape.bands[0].area].material;
                else
                    material = std::max_element(sketch.begin(),sketch.end(),
                        [](const auto& a,const auto& b){return a.area<b.area;})->material;
            }
            mean += weight*scale*crown.x[1];
            second += weight*square*(crown.xx[1]+crown.x[1]*crown.x[1]);
            lateral += weight*square*.5*(crown.xx[0]+crown.xx[2]);
        }
        if (area <= 0) return;
        mean /= area;
        lateral /= area;
        const double vertical = std::max(.01, second/area - mean*mean);
        put(material,area,mean,vertical,lateral);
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

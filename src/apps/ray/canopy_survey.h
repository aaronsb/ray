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
    if (sketch.size()<2) return {};
    const bool slender=c.xx[1] > 32*(c.xx[0]+c.xx[2]);
    // The coarse sketch retains separate material moments. A narrow
    // support and a broad upper surface can have a squat combined fit.
    // Partition by material in that case, even if some upper fragments
    // dip below the mean. Keep the existing height fit for thin shapes.
    const auto first=sketch.front().material;
    if (!slender) {
        const auto other=std::find_if(sketch.begin(),sketch.end(),
            [first](const auto& g){ return g.material!=first; });
        if (other==sketch.end()) return {};
        for (const auto& g : sketch)
            if (g.material!=first && g.material!=other->material) return {};
    }
    Profile result;
    double largest[2]{};
    for (const auto& g : sketch) {
        const int k = slender ? g.at[1] > c.x[1] : g.material!=first;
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
    if (result.bands[0].height>result.bands[1].height)
        std::swap(result.bands[0],result.bands[1]);
    const auto& [low,high] = result.bands;
    const double separation=high.height-low.height;
    if (slender) {
        if (separation < std::sqrt(low.vertical+high.vertical)) return {};
    } else {
        // A second splat is worthwhile only for a distinct wider top.
        // Similar footprints and coincident coatings keep one splat.
        if (high.lateral<=2.56*low.lateral ||
            separation<=.35*std::sqrt(low.vertical+high.vertical)) return {};
    }
    return result;
}

// The largest adjacent change bounds the contrast lost when a survey
// cell is unresolved. A uniform sheet needs no extra spatial refinement.
inline float coverContrast(const parametric::Planet::SurfaceRegion::CoverLayer& layer) {
    int jump=0;
    for (int k=0;k<64;++k) {
        const auto delta=[&](int i) { return std::abs(layer.density[k]-layer.density[i]); };
        if (k%8) jump=std::max(jump,delta(k-1));
        if (k>=8) jump=std::max(jump,delta(k-8));
    }
    return std::min(1.f, jump*(layer.areaRatio/255.f));
}

// Ask for finer samples above 24 contrast-weighted pixels per plot.
// Cap the extra reach below a full level and surrender it under pressure.
// This applies only to surveyed nodes, never to individual plant meshes.
inline float coverReach(float base,float pitch,float contrast,float pixel,float room,bool held,int level) {
    if (room<=0 || pixel<=0 || contrast<=0) return base;
    const float distance=pitch*contrast/(24.f*pixel)*(held ? 1.1f : 1.f);
    // Each L1 child needs four cached, halo-bearing regions. Spend less
    // of the available headroom before crossing that boundary.
    const float cap = level==2 ? .20f : .65f;
    return base+room*std::clamp(distance-base,0.f,cap*base);
}

// Two levels of a 2D Haar transform on the received 8x8 cover grid.
// Retain the magnitude of the horizontal, vertical and diagonal details.
// The original samples already carry the signal itself into optical area.
// No halo, placement enumeration or mesh generation is needed.
inline std::array<uint8_t,64> coverBands(const parametric::Planet::SurfaceRegion::CoverLayer& layer) {
    std::array<uint8_t,64> result{};
    std::array<int,16> sums{};
    const auto band=[](int a,int b,int c,int d,int samples) {
        const int h=a-b+c-d, v=a+b-c-d, diag=a-b-c+d;
        const float rms=std::sqrt(float(h*h+v*v+diag*diag))/(4*samples);
        // Compress before quantization. Smooth sites can vary by just
        // a few units of the 8-bit survey. Reserve 7 for strong edges.
        return std::min(7,int(std::sqrt(1.5f*rms)+.5f));
    };
    for (int j=0;j<4;++j) for (int i=0;i<4;++i) {
        const int k=16*j+2*i;
        const int a=layer.density[k], b=layer.density[k+1], c=layer.density[k+8], d=layer.density[k+9];
        sums[4*j+i]=a+b+c+d;
        const int detail=band(a,b,c,d,1);
        for (int offset : {0,1,8,9}) result[k+offset]=uint8_t(detail<<3);
    }
    for (int k : {0,2,8,10}) {
        const int coarse=band(sums[k],sums[k+1],sums[k+4],sums[k+5],4);
        const int start=16*(k/4)+2*(k%4);
        for (int j=0;j<4;++j) for (int i=0;i<4;++i) result[start+8*j+i]|=uint8_t(coarse);
    }
    return result;
}

// Resolve an area distribution per occupied sample on the local bed.
// L1 has four 8x8 surveys from its children. Higher levels have one.
// Do not consume crown RNG or generate fictitious placement identities.
template<class Sketches>
uint32_t cover(const parametric::Planet::SurfaceRegion::CoverLayer& layer,
               const parametric::Planet::Ground& ground, double sea,
               const std::vector<uint32_t>& models, const Sketches& sketches,
               std::map<uint32_t,std::vector<SplatLevels::Piece>>& pieces, int quadrant=-1, bool bands=false) {
    const auto& sketch=sketches[models[layer.model]][1];
    if (sketch.empty()) return 0;
    double area=0;
    for (const auto& g : sketch) area+=g.area;
    if (area<=0) return 0;
    const auto gains=bands ? coverBands(layer) : std::array<uint8_t,64>{};
    const int step=quadrant<0 ? 8 : 4;
    const int x0=quadrant<0 ? 0 : 32*(quadrant&1), z0=quadrant<0 ? 0 : 32*(quadrant>>1);
    const auto point=[&](int i,int j) {
        const auto& p=ground.point[j*65+i];
        return QVector3D(p[0],p[1],p[2]);
    };
    const auto& t=ground.tile;
    using namespace parametric::rules;
    Random rng{tupleHash({t.face,t.level,t.x,t.z,quadrant,41})};
    uint32_t count=0;
    for (int k=0; k<64; ++k) {
        // Keep sample phase fixed when density changes elsewhere.
        const double dx=rng.uniform(.32,.68), dz=rng.uniform(.32,.68);
        double sample=rng.uniform()*area;
        if (!layer.density[k]) continue;
        // Preserve the palette in expectation without duplicating the
        // entire footprint once for each material.
        auto material=sketch.back().material;
        for (const auto& g : sketch) {
            sample-=g.area;
            if (sample<=0) { material=g.material; break; }
        }
        const int i=x0+k%8*step, j=z0+k/8*step;
        const auto hit=ground.contact((i+dx*step)*t.cell(),(j+dz*step)*t.cell());
        if (hit.height<=sea) continue;
        const QVector3D at(hit.point[0],hit.point[1],hit.point[2]);
        const auto up=QVector3D(ground.origin[0]+hit.point[0],ground.origin[1]+hit.point[1],
                                ground.origin[2]+hit.point[2]).normalized();
        const auto e=point(i+step,j+step/2)-point(i,j+step/2);
        const auto f=point(i+step/2,j+step)-point(i+step/2,j);
        SplatLevels::Piece p;
        p.layer = SplatLevels::Layer::Sheet;
        p.spectrum=gains[k];
        p.area=QVector3D::crossProduct(e,f).length()*layer.areaRatio*(layer.density[k]/255.);
        if (p.area<=0) continue;
        p.at=at+up*(.5f*layer.heightM);
        for (int a=0,l=0; a<3; ++a) for (int b=a; b<3; ++b,++l)
            p.cov[l]=.58*.58*(e[a]*e[b]+f[a]*f[b])+layer.heightM*layer.heightM/12.*up[a]*up[b];
        for (int l : {0,3,5}) p.facing[l]=p.area/3;
        pieces[material].push_back(p);
        ++count;
    }
    return count;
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
        double bands[2]{}, measured = 0;
        const auto put = [&](uint32_t material, double area, double mean, double vertical, double lateral) {
            SplatLevels::Piece p;
            if (measured > 0)
                p.spectrum = uint8_t(std::lround(bands[0]/measured) | (std::lround(bands[1]/measured)<<3));
            p.at = at + up*float(mean);
            p.area = area * (single ? 1. : multiplicity);
            for (int a=0,k=0; a<3; ++a) for (int b=a; b<3; ++b,++k) {
                p.cov[k] = (a==b ? lateral : 0.) + (vertical-lateral)*up[a]*up[b];
                if (!single) p.cov[k] += .46*.46*(e[a]*e[b]+f[a]*f[b]);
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
            measured += weight;
            bands[0] += weight*(crown.spectrum & 7);
            bands[1] += weight*(crown.spectrum >> 3);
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

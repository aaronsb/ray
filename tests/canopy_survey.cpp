#include "canopy_survey.h"
#include "forest_density.h"
#include <set>


int main() {
    parametric::Planet::Ground bed{};
    bed.origin = {0,6371000,0};
    bed.tile.level = 2;
    for (int j=0; j<=64; ++j) for (int i=0; i<=64; ++i) {
        bed.point.push_back({8.f*i, 0.f, 8.f*j});
        bed.height.push_back(1);
    }
    RegionCache::Survey plots;
    for (int i=0; i<64; ++i)
        for (int k=0; k<6; ++k)
            plots[i].push_back({0,0,16.*(i%8)+1+2*k,16.*(i/8)+2+k,1,0,0});
    struct Crown { double area, x[3], xx[3]; };
    using Leaf = SplatLevels::Splat;
    std::vector<Crown> crowns{{3.,{0,4,0},{1,1,1}}};
    std::array<std::array<std::vector<Leaf>,2>,1> sketches{};
    sketches[0][1].push_back({{0,4,0},1,{},0,0,7});
    std::map<uint32_t,std::vector<SplatLevels::Piece>> pieces;
    const auto reduce = [&](double sea) {
        pieces.clear();
        return canopy_survey::reduce(plots,bed,sea,{0},crowns,sketches,pieces);
    };
    if (reduce(0) != 32*32*6) return 1;
    // Check every hierarchy choice available to either shadow map. Six
    // trees with 3 m² of leaf each occupy a 16 m plot on both pages.
    const auto checkArea = [&](bool surveyed, bool combine = true) {
        SplatLevels page;
        auto copy = pieces;
        page.build(copy, packNormal);
        std::vector<QVector3D> ground;
        for (const auto& p : bed.point) ground.emplace_back(p[0],p[1],p[2]);
        const bool grouped = bed.tile.level > 2;
        forest_density::crowns(page, ground, {0,1,0}, grouped, surveyed, combine);
        for (const auto& level : page.levels) {
            double area = 0;
            for (uint32_t i = 0; i < level.count; ++i) {
                const auto& s = page.splats[level.first+i];
                area += s.area;
                // Only surveyed stand groups carry a projection height.
                // The fixture has a 4 m crown centre over flat ground.
                const float height = grouped && surveyed && combine ? 4.f : 0.f;
                if (std::abs(s.spread - (2 + height)) > .001f) return false;
            }
            const double plotsAcross = bed.tile.size()/16;
            const double display = area / (plotsAcross*plotsAcross*18);
            if (std::abs(display - (grouped ? .47 : 1.)) > 1e-5) return false;
            if (std::abs(display*page.shadowAreaScale - (surveyed ? 1. : display)) > 1e-5) return false;
        }
        return !page.levels.empty();
    };
    if (!checkArea(true) || !checkArea(false)) return 20;
    const auto original = pieces.at(7);
    std::set<std::pair<int,int>> locations;
    std::array<int,1024> counts{};
    for (const auto& p : pieces.at(7)) {
        if (p.area != 3.) return 2;
        locations.emplace(std::lround(100*p.at.x()), std::lround(100*p.at.z()));
        counts.at(32*int(p.at.z()/16)+int(p.at.x()/16))++;
    }
    if (locations.size()!=6144 || std::count(counts.begin(),counts.end(),6)!=1024) return 3;
    for (int j=2; j<32; j+=4) for (int i=2; i<32; i+=4)
        for (int k=0; k<6; ++k)
            if (!locations.count({100*(16*i+1+2*k),100*(16*j+2+k)})) return 9;
    if (locations.count({100,200})) return 10; // adjacent copies shift inside their plots
    if (reduce(1) || !pieces.empty()) return 4;
    bed.tile.level = 3;
    for (auto& p : bed.point) p[0]*=2, p[2]*=2;
    for (int level=3; level<=6; ++level) {
        bed.tile.level = level;
        const int across = level <= 4 ? 64 : 32;
        const double width = bed.tile.size()/across;
        if (reduce(0) != across*across) return 5;
        for (const auto& p : pieces.at(7)) {
            if (p.area != 6*3*width*width/256) return 6;
            if (level == 3 && (p.cov[0] > 16 || p.cov[5] > 16)) return 22;
        }
        if (!checkArea(true) || !checkArea(false) || !checkArea(true,false)) return 21;
        for (auto& p : bed.point) p[0]*=2, p[2]*=2;
    }
    bed.tile.level = 3;
    for (auto& p : bed.point) p[0]/=16, p[2]/=16;
    // A slender mesh with distinct lower and upper material groups.
    // The two parts must not add roots, move the next plant, or add area.
    crowns[0] = {10.,{0,4,0},{.02,9,.02}};
    sketches[0][1] = {
        {{0,2,0}, 6, {.01f,0,0,1,0,.01f},0,0,7},
        {{0,7,0}, 3, {.09f,0,0,.25f,0,.09f},0,0,8},
        {{0,7,0}, 1, {.09f,0,0,.25f,0,.09f},0,0,9}};
    if (reduce(0)!=4096 || pieces.size()!=2) return 11;
    size_t total=0;
    for (const auto& [id,group] : pieces)
        for (const auto& p : group) {
            if ((id!=7 && id!=8) || p.area!=60.) return 12;
            ++total;
        }
    if (total!=4096) return 13;
    for (auto& p : bed.point) p[0]*=.5f, p[2]*=.5f;
    bed.tile.level = 2;
    if (reduce(0)!=6144 || pieces.size()!=2 || pieces.at(7).size()!=6144 || pieces.at(8).size()!=6144) return 14;
    for (size_t i=0; i<6144; ++i) {
        const auto& a=pieces.at(7)[i];
        const auto& b=pieces.at(8)[i];
        if (a.area!=6 || b.area!=4 || std::abs(a.at.y()-2)>.001 || std::abs(b.at.y()-7)>.001) return 15;
        const auto midpoint = a.at + (b.at-a.at)*.4f;
        if ((original[i].at-midpoint).length()>.0001f) return 16;
        if (std::abs(a.cov[3]-1)>.001 || std::abs(b.cov[3]-.25)>.001 || std::abs(b.cov[0]-.09)>.001) return 17;
    }
    if (reduce(1) || !pieces.empty()) return 18;
    for (auto& g : sketches[0][1]) g.at[1]=4;
    if (reduce(0)!=6144 || pieces.size()!=1) return 19;
    bed.tile.level = 3;
    for (auto& plot : plots) plot.clear();
    if (reduce(0)) return 7;
    bed.tile.level = 2;
    if (reduce(0)) return 8;
}

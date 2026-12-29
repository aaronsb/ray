#include "canopy_survey.h"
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
    struct Leaf { double area; uint32_t material; };
    const std::vector<Crown> crowns{{3.,{0,4,0},{1,1,1}}};
    std::array<std::array<std::vector<Leaf>,2>,1> sketches{};
    sketches[0][1].push_back({1,7});
    std::map<uint32_t,std::vector<SplatLevels::Piece>> pieces;
    const auto reduce = [&](double sea) {
        pieces.clear();
        return canopy_survey::reduce(plots,bed,sea,{0},crowns,sketches,pieces);
    };
    if (reduce(0) != 32*32*6) return 1;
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
    if (reduce(0) != 32*32) return 5;
    for (const auto& p : pieces.at(7)) if (p.area != 6*3*4) return 6;
    for (auto& plot : plots) plot.clear();
    if (reduce(0)) return 7;
    bed.tile.level = 2;
    if (reduce(0)) return 8;
}

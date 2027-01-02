#include "canopy_survey.h"
#include "forest_density.h"
#include "canopy_surface.h"
#include <set>


int main() {
    {
        using namespace canopy_survey;
        parametric::Planet::SurfaceRegion::CoverLayer cover{};
        cover.areaRatio=1;
        cover.density.fill(255);
        if (coverContrast(cover)!=0) return 51;
        cover.density[63]=0;
        if (coverContrast(cover)!=1) return 52;
        // A window twice as wide can resolve the same edge farther out.
        const auto reach=[](float pixel,float room,bool held=false) {
            return coverReach(1000,64,.5f,pixel,room,held,3);
        };
        if (coverReach(1000,64,1,.0001f,1,false,2)!=1200) return 54;
        if (reach(.002f,1)!=1000 || reach(.001f,1)<=1000 ||
            reach(.001f,1,true)<=reach(.001f,1) || reach(.001f,0)!=1000 ||
            reach(.0001f,1)!=1650 || reach(.0001f,.5f)!=1325) return 53;
    }
    // The distant material must integrate to the same leaf area for
    // sparse and detailed splats, regardless of sub-texel phase.
    for (float spread : {1.f, 15.f, 59.f, 340.f}) {
        using namespace canopy_surface;
        Grid grid(-.25f, 65.f);
        grid.add(3.75f, -4.5f, 768.f, spread, {1,0,0}, .5f, 7);
        grid.add(3.75f, -4.5f, 256.f, spread, {0,0,1}, 1.f, 7 << 3);
        grid.add(1.e6f, 0, 10.f, spread, {0,1,0}, 1.f, 0);
        double mass = 0;
        for (const auto& c : grid.cells) mass += c.mass;
        if (std::abs(mass-1.) > 1.e-5) return 40;
        std::vector<uint32_t> packed(bytes/4);
        grid.pack(packed.data());
        uint32_t total = 0;
        for (size_t i=0; i<packed.size(); i+=2) {
            if (packed[i+1] && ((packed[i]&255) != 221 || (packed[i]&0xff00) ||
                                std::abs(int((packed[i]>>16)&255)-128)>1)) return 41;
            if (packed[i+1] && ((packed[i]>>24)!=169 || ((packed[i+1]>>17)&127)!=95 ||
                                (packed[i+1]>>24)!=32)) return 55;
            total += packed[i+1]&0x1ffff;
        }
        if (std::abs(int(total)-1024) > 48) return 42;
    }
    {
        using namespace canopy_surface;
        for (unsigned code=0;code<64;++code) {
            auto spread=SplatLevels::encodeSpread(1.f,code);
            if (spectrum(spread)!=code || spectrum(2.f+code/128.f)!=code) return 56;
        }
        Grid grid(0,0);
        grid.add(16,16,128*step*step,1,{1,1,1},1,63);
        std::vector<uint32_t> packed(bytes/4);
        grid.pack(packed.data());
        const int i=2*(side/2*side+side/2);
        if (packed[i]!=0xffffffffu || packed[i+1]!=0x7fff0000u || packed[0] || packed[1]) return 57;
    }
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
    struct Crown { double area, x[3], xx[3]; uint8_t spectrum = 0; };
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
    const auto checkArea = [&](bool surveyed) {
        SplatLevels page;
        auto copy = pieces;
        page.build(copy, packNormal);
        std::vector<QVector3D> ground;
        for (const auto& p : bed.point) ground.emplace_back(p[0],p[1],p[2]);
        const bool grouped = bed.tile.level > 2;
        forest_density::crowns(page, ground, {0,1,0}, grouped, surveyed);
        for (const auto& level : page.levels) {
            if (crowns[0].spectrum && page.splats[level.first].spread != 2.f+42.f/128.f) return false;
            double area = 0;
            for (uint32_t i = 0; i < level.count; ++i) area += page.splats[level.first+i].area;
            const double plotsAcross = bed.tile.size()/16;
            const double display = area / (plotsAcross*plotsAcross*18);
            if (std::abs(display - (grouped ? .47 : 1.)) > 1e-5) return false;
            if (std::abs(display*page.shadowAreaScale - (surveyed ? 1. : display)) > 1e-5) return false;
        }
        return !page.levels.empty();
    };
    if (!checkArea(true) || !checkArea(false)) return 20;
    crowns[0].spectrum = 42;
    if (reduce(0)!=32*32*6 || pieces.at(7).front().spectrum!=42 || !checkArea(true)) return 24;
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
    if (reduce(0) != 32*32) return 5;
    for (const auto& p : pieces.at(7)) if (p.area != 6*3*4) return 6;
    if (!checkArea(true) || !checkArea(false)) return 21;
    for (auto& p : bed.point) p[0]*=.5f, p[2]*=.5f;
    // A slender mesh with distinct lower and upper material groups.
    // The two parts must not add roots, move the next plant, or add area.
    crowns[0] = {10.,{0,4,0},{.02,9,.02}};
    sketches[0][1] = {
        {{0,2,0}, 6, {.01f,0,0,1,0,.01f},0,0,7},
        {{0,7,0}, 3, {.09f,0,0,.25f,0,.09f},0,0,8},
        {{0,7,0}, 1, {.09f,0,0,.25f,0,.09f},0,0,9}};
    if (reduce(0)!=1024 || pieces.size()!=2) return 11;
    size_t total=0;
    for (const auto& [id,group] : pieces)
        for (const auto& p : group) {
            if ((id!=7 && id!=8) || p.area!=240.) return 12;
            ++total;
        }
    if (total!=1024) return 13;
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
    // A broad upper material with part of its area below the mesh mean.
    // Compact input, reordered materials and a one-material control.
    {
        const Crown wide{10.,{0,4.5,0},{2.,4.,2.}};
        std::vector<Leaf> top{
            {{0,6,0},6,{3,0,0,1,0,3},0,0,8},
            {{0,2,0},2,{.1f,0,0,2,0,.1f},0,0,7},
            {{0,4,0},2,{1,0,0,.5f,0,1},0,0,8}};
        const auto fit=canopy_survey::profile(wide,top);
        if (!fit.split() || fit.bands[0].material!=7 || fit.bands[1].material!=8 ||
            fit.bands[1].height!=5.5 || fit.bands[1].area!=.8 ||
            fit.bands[1].lateral!=2.5 || fit.bands[1].vertical!=1.625) return 25;
        std::swap(top[0],top[1]);
        if (canopy_survey::profile(wide,top).bands[1].height!=5.5) return 26;
        for (auto& g : top) g.shape[0]=g.shape[5]=1;
        if (canopy_survey::profile(wide,top).split()) return 27;
        top[0].shape[0]=top[0].shape[5]=.1f;
        top[0].material=8;
        if (canopy_survey::profile(wide,top).split()) return 28;
    }
    for (auto& g : sketches[0][1]) g.at[1]=4;
    if (reduce(0)!=6144 || pieces.size()!=1) return 19;
    bed.tile.level = 3;
    for (auto& plot : plots) plot.clear();
    if (reduce(0)) return 7;
    bed.tile.level = 2;
    if (reduce(0)) return 8;

    // Uniform cover integrates to the same area at any sampling density.
    // All four quadrants together must cover exactly one parent tile.
    parametric::Planet::SurfaceRegion::CoverLayer field{0,1.5f,2.f,{}};
    // Separate the pair and quadrant scales without manufacturing
    // contrast in a constant layer. Rotating the signal preserves RMS.
    for (int mode=0; mode<5; ++mode) {
        for (int i=0;i<64;++i) {
            const int x=i%8, y=i/8;
            const int phase=mode==0 ? 0 : mode==1 ? x : mode==2 ? y : mode==3 ? x/2 : y/2;
            field.density[i]=(phase&1) ? 160 : 96;
        }
        const int expected=mode==0 ? 0 : mode<3 ? 56 : 7;
        for (auto v : canopy_survey::coverBands(field)) if (v!=expected) return 43;
    }
    pieces.clear();
    if (canopy_survey::cover(field,bed,0.,{0},sketches,pieces,-1,true)!=64) return 44;
    auto coded = pieces;
    SplatLevels measured;
    measured.build(pieces,packNormal);
    std::vector<QVector3D> floor;
    for (const auto& p : bed.point) floor.emplace_back(p[0],p[1],p[2]);
    forest_density::crowns(measured,floor,{0,1,0},true,true,64);
    for (const auto& s : measured.splats) if (s.spread!=3.f+7.f/128.f) return 45;
    pieces.clear();
    if (canopy_survey::cover(field,bed,0.,{0},sketches,pieces)!=64) return 46;
    for (const auto& [key,list] : pieces) {
        const auto& other=coded.at(key);
        if (other.size()!=list.size()) return 47;
        for (size_t i=0;i<list.size();++i) {
            if (list[i].spectrum || list[i].at!=other[i].at ||
                list[i].area!=other[i].area || list[i].cov!=other[i].cov) return 48;
        }
    }
    pieces.clear();
    field.density.fill(255);
    const auto layer = [&](double sea, int q=-1) {
        return canopy_survey::cover(field,bed,sea,{0},sketches,pieces,q);
    };
    if (layer(1) || !pieces.empty() || layer(0)!=64) return 21;
    auto totalArea = [&] {
        double sum=0;
        for (const auto& [key,group] : pieces)
            for (const auto& p : group) sum+=p.area;
        return sum;
    };
    if (totalArea()!=512.*512*2) return 22;
    {
        SplatLevels page;
        SplatLevels::Piece mixed[2]={pieces.begin()->second.front(),{}};
        page.build(pieces,packNormal);
        if (page.levels.size()<2) return 29;
        for (const auto& s : page.splats) if (s.spread!=3.f) return 30;
        mixed[1].area=1;
        if (SplatLevels::merge(mixed,2).layer != SplatLevels::Layer::Object) return 31;

        // One material shared by canopy, surveyed cover and cached groups.
        // Unequal runs cross the 64-piece boundary at different places.
        pieces.clear();
        for (int i=0; i<75; ++i) for (int k=0; k<3; ++k) {
            if (i>=65+5*k) continue;
            auto p = mixed[0];
            p.layer = static_cast<SplatLevels::Layer>(k);
            p.at[0] = float(i);
            p.area = 1;
            p.spectrum = 17;
            pieces[9].push_back(p);
        }
        SplatLevels shared;
        shared.build(pieces,packNormal);
        forest_density::crowns(shared,floor,{0,1,0},false,true,64);
        if (shared.levels.back().count != 3) return 49;
        for (size_t l=0; l<shared.levels.size(); ++l) {
            const auto& level = shared.levels[l];
            std::array<float,3> area{};
            for (uint32_t i=level.first; i<level.first+level.count; ++i) {
                const auto& s = shared.splats[i];
                int k = int(s.spread)-2;
                if (k<0 || k>2 || s.lowCover() != (k!=0) || s.material != 9 ||
                    s.spread != 2+k+17.f/128) return 50;
                area[k] += s.area;
                if (l<3) continue;
                const auto& fine = shared.levels[l-3];
                const auto first = s.below>>7, count = s.below&127;
                if (!count || first<fine.first || first+count>fine.first+fine.count) return 51;
                float sum = 0;
                for (uint32_t j=first; j<first+count; ++j) {
                    if (shared.splats[j].spread != s.spread) return 52;
                    sum += shared.splats[j].area;
                }
                if (sum != s.area) return 53;
            }
            if (area != std::array<float,3>{65,70,75}) return 54;
        }
    }
    pieces.clear();
    for (int q=0;q<4;++q) if (layer(0,q)!=64) return 23;
    if (totalArea()!=512.*512*2) return 24;
    locations.clear();
    for (const auto& [key,group] : pieces) for (const auto& p : group) {
        if (std::abs(p.at.y()-.75f)>.001f || p.cov[0]<=0 || p.cov[5]<=0) return 25;
        locations.emplace(int(p.at.x()/32),int(p.at.z()/32));
    }
    if (locations.size()!=256) return 26;
    pieces.clear();
    field.density.fill(0);
    if (layer(0) || !pieces.empty()) return 27;
    field.density[3]=51;
    if (layer(0)!=1 || std::abs(totalArea()-64.*64*2/5)>.001) return 28;
}

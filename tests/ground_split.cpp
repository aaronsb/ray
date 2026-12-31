// The tiles of ground that a view asks for on a planet with coasts: that they
// find a slot, that they come to rest, and that a coast looks sharp from orbit.
//
// Which tile splits, what the lens and coasts add, what lies below the horizon
// and how the share moves all come from ground_split.h, as in the viewer. The
// walk from tile to tile and the frames are written anew here. So this test
// cannot see a fault in LiveLand::visit or LiveLand::update, such as a share that
// is never renewed, nor how long tiles take. RAY_LOG_LAND=1 shows those.
#include "focus.h"
#include "ground_split.h"
#include "scatter_shadow.h"
#include "reflected_cover.h"
#include "glsl.h"
namespace glsl {
using uint = unsigned;
#include "../shaders/includes/field/scatter_shadow.glsl"
#include "../shaders/includes/field/hill_query.glsl"
}
#include "ground_seam.h"
#include <array>
#include <atomic>
#include <cstdio>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace land_math;
using parametric::Planet;
using Tile = Planet::Tile;
static std::atomic<int> failures{0};
static void check(bool ok, const std::string& what) {
    if (!ok) ++failures, printf("FAILED: %s\n", what.c_str());
}

// What the walk needs of a tile, as LiveLand::make works it out.
struct Node { bool coast; Vec origin; QVector3D axis[3], lo, hi; };
class Tiles {
  public:
    explicit Tiles(const Planet& planet) : planet(planet) {}
    const Node& at(const Tile& t) {
        const std::array<int64_t, 4> key{t.face, t.level, t.x, t.z};
        {
            std::lock_guard hold(lock);
            if (const auto it = made.find(key); it != made.end()) return *it->second;
        }
        const auto g = planet.surface(t);
        auto n = std::make_unique<Node>();
        n->coast = g.low == float(planet.seaLevel()) && g.high > g.low, n->origin = g.origin;
        const Vec up = unit(g.origin), z = unit(cross({g.point[64][0] - g.point[0][0], g.point[64][1] - g.point[0][1], g.point[64][2] - g.point[0][2]}, up));
        n->axis[0] = narrow(cross(up, z)), n->axis[1] = narrow(up), n->axis[2] = narrow(z);
        n->lo = QVector3D(1e30f, 1e30f, 1e30f), n->hi = -n->lo;
        for (const auto& p : g.point)
            for (int k = 0; k < 3; ++k) {
                const float along = QVector3D::dotProduct(narrow(p), n->axis[k]);
                n->lo[k] = std::min(n->lo[k], along), n->hi[k] = std::max(n->hi[k], along);
            }
        std::lock_guard hold(lock);
        return *made.emplace(key, std::move(n)).first->second;
    }

  private:
    const Planet& planet;
    std::mutex lock;
    std::map<std::array<int64_t, 4>, std::unique_ptr<Node>> made;
};

// A camera at rest, frame after frame. Tiles take some frames to get ready.
struct Walk {
    Tiles& tiles;
    Vec eye;
    ground_split::View view;
    int frame = 0, asked = 0, shown = 0;
    bool waits = false;
    float widest = 0; // cell of a coast in the picture, in pixels
    int odd = 0;      // coasts with cells of 4 km beside ground with cells of 8 km
    std::map<std::array<int64_t, 4>, int> since, split;
    int delay = 6; // frames until a tile is ready

    bool ready(const Tile& t) {
        ++asked;
        const int first = since.try_emplace({t.face, t.level, t.x, t.z}, frame).first->second;
        if (frame - first >= delay) return true;
        waits = true;
        return false;
    }
    void visit(const Tile& t) {
        const Node& n = tiles.at(t);
        const QVector3D d = narrow(Vec{eye[0] - n.origin[0], eye[1] - n.origin[1], eye[2] - n.origin[2]});
        const float away = ground_split::outside(d, n.axis, n.lo, n.hi).length(), radius = (n.hi - n.lo).length() / 2;
        QVector3D middle = -d;
        for (int k = 0; k < 3; ++k) middle += (n.lo[k] + n.hi[k]) / 2 * n.axis[k];
        const std::array<int64_t, 4> key{t.face, t.level, t.x, t.z};
        const auto last = split.find(key);
        if (view.splits(t, n.coast, middle, radius, away, last != split.end() && last->second + 1 >= frame)) {
            bool all = true;
            for (int i = 0; i < 4; ++i)
                if (!ground_split::hidden(t.child(i), eye)) all &= ready(t.child(i));
            if (all) {
                split[key] = frame;
                for (int i = 0; i < 4; ++i)
                    if (!ground_split::hidden(t.child(i), eye)) visit(t.child(i));
                return;
            }
        }
        ++shown;
        if (n.coast && view.sees(middle, radius)) widest = std::max(widest, float(t.cell()) / (away * view.pixel));
        // A tile that split lies up to one and a half times its width closer
        // than the furthest of its four.
        const float wide = float(Tile{0, ground_split::widest, 0, 0}.size());
        odd += n.coast && t.level < ground_split::widest && away > (ground_split::fine * view.lens * 1.1f + 1.5f) * wide;
    }
    void look() {
        asked = shown = odd = 0, waits = false, widest = 0;
        for (int face = 0; face < 6; ++face) {
            const Tile whole{face, Planet::levels - 1, 0, 0};
            if (!ground_split::hidden(whole, eye) && ready(whole)) visit(whole);
        }
    }
    void next() {
        look();
        const float before = view.share;
        view.share = ground_split::coastShare(before, asked, waits);
        if (waits && view.share > before) hasty = true;
        ++frame;
    }
    bool hasty = false; // the share rose while tiles were on their way
    // The first frame of a picture for a file, as in LiveLand::update.
    void picture() {
        delay = 0, view.share = 0;
        for (look();; look()) {
            const float more = ground_split::firstShare(view.share, asked);
            if (more <= view.share) break;
            view.share = more;
        }
    }
};

// Rendered boundary vertices must lie on the coarse polyline, including
// where the neighbouring face numbers its edges in a different direction.
static void seams() {
    using namespace ground_seam;
    std::array<bool,side*side+4*side> used{};
    for (int i = 0; i < int(used.size()); ++i) {
        const int k = packed(i);
        check(k >= 0 && k < int(used.size()) && !used.at(k), "rim packing is a permutation");
        used.at(k) = true;
    }

    const Planet planet(1,.5,parametric::platesFor(1,.5));
    const auto verify = [&](Tile tile, int edge) {
        const auto across = tile.neighbor(edge);
        const Tile coarse{across.face, across.level+1, across.x/2, across.z/2};
        const auto fine = planet.surface(tile), wide = planet.surface(coarse);
        const Vec delta{wide.origin[0]-fine.origin[0], wide.origin[1]-fine.origin[1], wide.origin[2]-fine.origin[2]};
        std::vector<Vertex> source;
        for (const auto& p : wide.point) source.push_back({p[0],p[1],p[2],0,1,0,0,0});
        Rim rim{};
        join(rim,tile,edge,across,coarse,delta,source.data(),nullptr);
        double moved = 0;
        for (int k = 0; k <= cells; ++k) {
            const auto& v = rim[packed(at(edge,k))];
            const auto& p = fine.point[at(edge,k)];
            const Vec world{fine.origin[0]+p[0], fine.origin[1]+p[1], fine.origin[2]+p[2]};
            auto uv = Planet::within(world,coarse);
            for (double& x : uv) x = std::clamp(std::round(2*x/coarse.cell())*.5,0.,double(cells));
            const auto& a = wide.point[int(uv[1])*side+int(uv[0])];
            const auto& b = wide.point[int(std::ceil(uv[1]))*side+int(std::ceil(uv[0]))];
            const float corrected[]{v.px,v.py,v.pz};
            for (int c = 0; c < 3; ++c) {
                const double expected = delta[c] + .5*(a[c]+b[c]);
                check(std::abs(corrected[c]-expected) < .001, "displayed edge follows coarse segments");
                moved = std::max(moved,std::abs(p[c]-expected));
            }
        }
        return moved;
    };
    // The island seen at 43.184 S, 149.377 W, looking east at 851 m.
    const double gap = verify({3,3,1501,7962},2);
    check(gap > 5, "control edge has a visible height mismatch");
    printf("Island: corrected a %.2f m component gap between 16 and 32 m cells\n", gap);
    constexpr int last = (1 << (Planet::levels-4)) - 1;
    for (int face = 0; face < 6; ++face)
        for (int e = 0; e < 4; ++e)
            verify({face,3,e==0 ? 0 : e==1 ? last : 4211, e==2 ? 0 : e==3 ? last : 1234},e);
}

static void horizonShadows() {
    check(glsl::hillCertain(-160,12,3000,0) && glsl::hillCertain(160,12,3000,0),
          "a known ridge can settle both occlusion and sunlight");
    check(!glsl::hillCertain(3000,768,1000,.01f) && !glsl::hillCertain(-3000,768,1000,1),
          "a fading or clamped hill sample cannot suppress terrain rays");
    check(!glsl::hillCertain(1e6f,12,-1e6f,0) && !glsl::hillCertain(20,12,1000,0),
          "missing support and soft edges require a ray");
    using namespace scatter_shadow;
    constexpr uint64_t mib = 1ull << 20;
    check(fits(4096*mib, 2624*mib, 1024*mib, 160*mib, 288*mib),
          "both shadow maps fit at the reserve boundary");
    check(!fits(4096*mib, 2624*mib+1, 1024*mib, 160*mib, 288*mib),
          "fitting the display alone must not strand the staging buffer");
    check(!fits(0,0,0,1,1) && !fits(100,101,0,1,1) && !fits(100,0,1,UINT64_MAX,1),
          "unknown, overcommitted and oversized requests leave the local maps intact");
    Coverage h;
    h.page(0,10,0,true);
    h.page(4,3000,2700,false);
    check(h.ready(5900)==0,"standing instances and empty pages alone need no coarse grid");
    h.page(7,23000,22000,true);
    check(h.ready(5900)>30000 && h.includes(7,23000),"a distant stand supports the outer grid");
    check(!h.includes(0,0) && !h.includes(7,radius+margin) && !h.includes(topStand+1,1000),
          "hierarchy and distance bound the additional work");
    h.page(5,8000,7800,false);
    check(h.ready(5900)>30000,"an empty opening does not end the shadow map");
    h.page(topStand+1,22000,21000,false);
    check(h.ready(5900)==0,"the only caster is outside the supported area");
    h.page(6,13000,12000,true);
    check(h.ready(5900)==21000-margin,"stop before the first unsupported page");
    h.page(topStand+1,5600,4900,false);
    check(h.ready(5900)==0,"do not replace a sharper, longer map");

    check(pack(0,2,false)==(4u<<24 | 8388608u) && pack(-8192,.5,false)==(1u<<24),
          "near grid precision and extent are unchanged");
    for (float at : {-49000.f,-21500.f,0.f,27000.f,43000.f}) {
        const auto code = pack(at,4,true);
        check(std::abs(glsl::scatterShare(code,4096,at,true)-std::exp(-.375f))<1e-6,
              "the shader finds the centre of a distant caster on either side of the eye");
        check(glsl::scatterShare(code,4096,at-100,true)<.48 &&
              glsl::scatterShare(code,4096,at+100,true)>.9999,
              "a receiver facing the sun lies in front of the caster");
        check(glsl::scatterShare(code,0,at-100,true)==1,"clear cells are exactly transparent");
    }
    const auto broad = pack(10000,256,true);
    check(glsl::scatterShare(broad,4096,10256,true)>.88 && glsl::scatterShare(broad,4096,10256,true)<.9,
          "outer depth spread exceeds the original byte range");
    check(clumped(.1f,1,1)==.1f && clumped(.1f,1,10000)<.06f,
          "sub-cell opacity preserves gaps without thinning resolved casters");
    check(glsl::scatterBlend(3000,5900)==0 && glsl::scatterBlend(4500,5900)>0 &&
          glsl::scatterBlend(4500,5900)<1 && glsl::scatterBlend(5500,5900)==1,
          "the two map weights meet inside their support");
    check(glsl::scatterExit(6000,32000)==0 && glsl::scatterExit(30000,32000)==0 &&
          glsl::scatterExit(32000,32000)==1,"direct light fades only at the outer edge");
    using scatter_shadow::standingCount;
    check(standingCount(4, 36, 24, true, -1) == 4 && standingCount(4, 36, 24, true, 0) == 28 &&
          standingCount(4, 12, 24, true, 1) == 12 && standingCount(4, 36, 24, false, 0) == 4,
          "only displayed layered instances cast alongside the trees");
}

static void approach() {
    struct Page { Tile tile; bool ready; };
    const Tile home{4, 0, 12843, 15701};
    Page root{{home.face, Planet::levels - 1, 0, 0}, true};
    std::array<Page, 4 * (Planet::levels - 1)> children;
    int count = 0;
    auto prepare = [&](int stop, int refused) {
        count = 0;
        ground_split::approach(root, home,
            [&](const Tile& t) { return t.level == refused && (t.x & 1) && (t.z & 1); },
            [&](const Tile& t, const Page* parent) -> Page& {
                const int l = parent->tile.level;
                check(parent->ready && parent->tile == Tile{home.face, l, home.x >> l, home.z >> l},
                      "only refine the ready branch above the landing");
                check(t == parent->tile.child(count % 4), "prepare a complete sibling group");
                return children[count++] = {t, t.level != stop};
            });
    };
    prepare(-1, -1);
    check(count == int(children.size()), "one group per level");
    prepare(1, -1);
    check(count == int(children.size()) - 4, "wait for the missing parent");
    prepare(-1, 1);
    check(count == int(children.size()) - 8, "skip the whole refused group");
    root.ready = false;
    prepare(-1, -1);
    check(count == 0, "wait for the root");
}

// Rising above a grove, the sibling to the south enters the loose
// horizon bound while the nearest part of it is still out of sight.
static void risingHorizon() {
    const Tile pending{1, 13, 5, 1}, grove{1, 13, 5, 0};
    const Vec up = unit({-4661683.15934, 4033627.51970, 1612228.53338});
    const auto hiddenAt = [&](double height) {
        Vec eye = up;
        for (auto& x : eye) x *= Planet::radius + height;
        return [eye](const Tile& t) { return ground_split::hidden(t, eye); };
    };
    auto crossing = hiddenAt(869.56);
    check(hiddenAt(820)(pending) && !crossing(pending), "the new page is requested during ascent");
    check(ground_split::beyondHorizon(pending, crossing), "the waiting sibling can stay out of the cut");
    check(!ground_split::beyondHorizon(grove, crossing), "keep the grove");
    check(!ground_split::beyondHorizon(pending, hiddenAt(7000)), "even one exposed quadrant needs coverage");
    check(!ground_split::beyondHorizon(Tile{}, crossing), "never subdivide a leaf");
}

static void mirrorCrown() {
    using namespace reflected_cover;
    Grid grid(-.1f, 0.f, 2.5f);
    // Both crowns fall around the same sample at a block boundary.
    const int middle = side / 2;
    const int index = middle * side + middle;
    const int group = (middle / block) * across + middle / block;
    grid.add(-1.75f, -80.f, 1.25f, 24, 4, 4, {1, 0, 0});
    grid.add(-1.75f, -70.f, 1.25f, 24, 4, 4, {0, 1, 0});
    const auto& c = grid.cells[index];
    check(c.mass > 0 && std::abs(c.mean + 75) < .001 && std::abs(c.moment / c.mass - 29) < .001,
          "overlapping crowns retain height and vertical spread");
    std::vector<uint32_t> data(2 * layer, UINT32_MAX);
    grid.pack(data.data());
    const auto tint = data[2 * index + 1];
    check((tint >> 24) && (tint & 255u) == 180u && ((tint >> 8) & 255u) == 180u && !(tint & 0xff0000u),
          "equal areas retain both colours in linear light");
    const auto* bounds = data.data() + 2 * side * side;
    check(bounds[2 * group] < 8388608 - 90 * 128 && bounds[2 * group + 1] > 8388608 - 60 * 128,
          "block encloses both crowns below the eye");
    check(data[0] == 0 && data[1] == 0 && bounds[1] == 0, "empty squares clear previous cover");
    check(grid.cells[index - 1].mass > 0 && bounds[2 * (group - 1) + 1] > 0, "crown crosses a block boundary");
}

int main() {
    mirrorCrown();
    risingHorizon();
    approach();
    horizonShadows();
    seams();
    using ground_split::castsOnLanding;
    const QVector3D light(.8f,.6f,0);
    check(castsOnLanding({8000,6000,0}, light, 50, 128), "oblique incoming light");
    check(!castsOnLanding({-8000,-6000,0}, light, 50, 128), "tile behind the observer");
    check(castsOnLanding({8000,6000,178}, light, 50, 128), "shadow touches landing footprint");
    check(!castsOnLanding({8000,6000,179}, light, 50, 128), "unrelated weather can refine later");
    check(castsOnLanding({}, light, 50, 128), "observer within cloud bounds");
    check(ground_split::moreCover(0, 83), "low cover arrived after empty map");
    check(ground_split::moreCover(83, 221), "incomplete footprint filled in");
    check(!ground_split::moreCover(221, 245), "turning near the page edge");
    check(!ground_split::moreCover(221, 0), "keep valid shadows on ascent");
    ground_split::ShadowCoverage forest{false, 1800};
    check(forest.ready() == 0, "no directional shadow before casters arrive");
    forest.page(2, 800, 0, true);
    check(forest.ready() == 5600 && forest.includes(2, 800, 0), "crowns below an airborne camera still cast");
    forest.page(4, 3100, 3000, false);
    check(forest.includes(4, 3100, 3000) && forest.ready() == 5600, "a resolved clearing doesn't end the stand");
    forest.page(5, 4400, 4200, true);
    check(!forest.includes(5, 4400, 4200) && forest.ready() == 4200, "stop before unsupported pages");
    forest.page(0, 1, 0, true);
    check(forest.ready() == 1800 && !forest.includes(0, 1, 0), "standing geometry casts once at local resolution");
    ground_split::ShadowCoverage high{false, 1800};
    high.page(3, 7000, 0, true);
    check(high.reach() == 6000 && high.ready() == 0, "no false coverage beyond the map");
    check(!high.includes(3, 7000, 0), "a dormant grid does not gather distant pages");
    high.page(4, 6290, 0, true);
    high.page(4, 7000, 3000, true);
    check(high.ready() == 6000 && high.includes(4, 7000, 3000) && !high.includes(4, 9000, 6400),
          "the first active map covers the horizontal disc even during descent");
    ground_split::ShadowCoverage low{true, 1800};
    low.page(1, 100, 0, true);
    low.page(2, 500, 400, true);
    check(low.ready() == 400 && !low.includes(2, 500, 400), "retain the low cover footprint");
    using ground_split::scatterReach;
    check(scatterReach(1, 280, 0, 72), "fine support through local sun blend");
    check(scatterReach(2, 500, 50, 197), "intermediate pages above small worlds");
    check(scatterReach(2, 800, 50, 197), "compact cover survives through the shadow fade");
    check(!scatterReach(2, 800, 197, 197), "compact cover stays inside its horizontal footprint");
    check(!scatterReach(2, 900, 50, 197), "release compact pages when the shadow has faded");
    check(!scatterReach(1, 110, 80, 72), "no extra horizontal fetches");
    check(!scatterReach(1, 301, 0, 72), "release fine support beyond local light reach");
    check(scatterReach(1, 390, 200, 405), "magnified views retain normal reach");
    parametric::PlanetSpec spec;
    spec.landforms = "plates", spec.sea = .71;
    const Planet planet = planetOf(spec);
    const LandFrame start = LandFrame::above(planet.home());
    Tiles tiles(planet);
    const float floor = float(planet.height(planet.home(), 2));
    // The views of scenes/planet/continents.scene, and some above its start.
    struct Look { const char* name; QVector3D at, to; };
    const std::vector<Look> looks{{"start on foot", {0, floor + 1.8f, 0}, {0, floor + 1.8f, -1000}}, {"start", {0, 900, 0}, {0, 760.8f, -990.3f}},
                                  {"20 km", {0, 20000, 0}, {0, 19658, -940}}, {"400 km", {0, 400000, 0}, {0, 399500, -866}},
                                  {"coast", {-809065.24f, -225594.89f, -1472798.11f}, {-808546.28f, -225711.42f, -1473644.93f}},
                                  {"orbit", {-2011458.15f, 4738855.78f, 1350844.81f}, {-2011215.49f, 4737976.01f, 1350436.01f}}};
    struct Lens { float lines, millimeters; };
    std::vector<std::pair<const Look*, Lens>> all;
    for (const auto& l : looks) for (const Lens s : {Lens{997, 30}, {1440, 30}, {2160, 30}, {997, 100}}) all.push_back({&l, s});
    std::vector<std::string> said(all.size());
    std::atomic<size_t> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < 8; ++t)
        pool.emplace_back([&] {
            for (size_t i; (i = next++) < all.size();) {
                const auto& [look, lens] = all[i];
                const std::string name = std::string(look->name) + ", " + std::to_string(int(lens.lines)) + " lines, " + std::to_string(int(lens.millimeters)) + " mm";
                Walk first{tiles, start.toWorld(look->at), {}};
                auto& view = first.view;
                const float film = 24 / lens.millimeters;
                view.pixel = film / lens.lines, view.lens = std::max(1.f, 1 / view.pixel / 1500);
                const Vec to = start.toWorld(look->to);
                view.focus.forward = narrow(unit({to[0] - first.eye[0], to[1] - first.eye[1], to[2] - first.eye[2]}));
                view.focus.right = QVector3D::crossProduct(view.focus.forward, narrow(unit(first.eye))).normalized();
                view.focus.down = QVector3D::crossProduct(view.focus.forward, view.focus.right);
                view.focus.corner = .5f * film * std::hypot(1.f, 1833.f / 997);
                view.soon = view.focus;
                Walk bare = first; // the same without a rule for coasts
                bare.view.share = 0, bare.delay = 0, bare.look();
                const int plain = bare.asked;
                Walk picture = first;
                picture.picture();
                int peak = 0;
                float rest[2]{};
                for (const int from : {0, 1}) {
                    Walk w = first;
                    w.view.share = float(from);
                    float least = 1, most = 0;
                    constexpr int count = 1700;
                    for (int f = 0; f < count; ++f) {
                        w.next();
                        peak = std::max(peak, w.asked);
                        if (f >= count - 300) least = std::min(least, w.view.share), most = std::max(most, w.view.share);
                    }
                    const std::string here = name + (from ? "" : ", from a share of 0");
                    check(least == most, here + ": tiles come to rest");
                    check(!w.hasty, here + ": coasts ask for more only when all tiles are there");
                    if (plain < ground_split::ample - 20) check(from ? true : w.view.share == 1 || w.asked >= ground_split::ample - 20, here + ": coasts come back while there is room");
                    if (plain <= ground_split::most) check(w.asked <= ground_split::most && peak <= ground_split::room, here + ": every tile finds a slot");
                    else check(w.view.share == 0, here + ": coasts ask for nothing where there is no room anyway");
                    if (std::string(look->name) == "orbit" && lens.millimeters == 30 && lens.lines < 1200) check(w.view.share == 1 && w.widest < 2.3f, here + ": coasts have cells of 2 pixels");
                    check(w.odd == 0, here + ": no coast shows mountains that its surroundings hide");
                    rest[from] = w.view.share;
                    if (!from) continue;
                    char line[256];
                    std::snprintf(line, sizeof line, "%-32s %4d slots without the rule, %4d with it, %4d at most, share %.2f, or %.2f from 0. A picture %d with %.1f. Coast cells up to %.1f pixels", name.c_str(), plain, w.asked, peak, rest[1], rest[0], picture.asked, picture.view.share, w.widest);
                    said[i] = line;
                }
                if (plain <= ground_split::most) check(picture.asked <= ground_split::room, name + ": every tile of the first picture finds a slot");
                if (plain < 700 && lens.lines < 1000) check(picture.view.share == 1, name + ": the first picture has its coasts");
            }
        });
    for (auto& t : pool) t.join();
    // Mountains rise up to 9 km, and show over the horizon from 338 km away.
    const Vec foot = unit(planet.home());
    const auto along = [&](double km) {
        const Vec side = unit(cross(foot, {0, 1, 0}));
        const double a = km * 1000 / Planet::radius;
        Vec out;
        for (int k = 0; k < 3; ++k) out[k] = foot[k] * std::cos(a) + side[k] * std::sin(a);
        return Planet::under(out, 0);
    };
    const Vec eye{foot[0] * (Planet::radius + 2), foot[1] * (Planet::radius + 2), foot[2] * (Planet::radius + 2)};
    // The sea of trenches and hollows lies lower than height 0, which adds 80 km.
    check(!ground_split::hidden(along(330), eye) && ground_split::hidden(along(440), eye), "what a summit of 9 km could show is not hidden, and what lies beyond is");
    for (const auto& s : said) printf("%s\n", s.c_str());
    if (failures) return printf("%d failed\n", int(failures)), 1;
    printf("ground split ok\n");
}

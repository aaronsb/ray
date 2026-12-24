// The tiles of ground that a view asks for on a planet with coasts: that they
// find a slot, that they come to rest, and that a coast looks sharp from orbit.
// It walks the tiles as LiveLand::visit does, by the same rules, without a card.
#include "focus.h"
#include "ground_split.h"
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
    Focus focus;
    float film, pixel, lens;
    float share = 1;
    int frame = 0, asked = 0, shown = 0;
    bool waits = false;
    float widest = 0; // cell of a coast in the picture, in pixels
    int odd = 0;      // coasts with cells of 4 km beside ground with cells of 8 km
    std::map<std::array<int64_t, 4>, int> since;

    bool ready(const Tile& t) {
        ++asked;
        const int first = since.try_emplace({t.face, t.level, t.x, t.z}, frame).first->second;
        if (frame - first >= 6) return true;
        waits = true;
        return false;
    }
    void visit(const Tile& t) {
        const Node& n = tiles.at(t);
        const QVector3D d = narrow(Vec{eye[0] - n.origin[0], eye[1] - n.origin[1], eye[2] - n.origin[2]});
        const float away = ground_split::outside(d, n.axis, n.lo, n.hi).length(), radius = (n.hi - n.lo).length() / 2;
        QVector3D middle = -d;
        for (int k = 0; k < 3; ++k) middle += (n.lo[k] + n.hi[k]) / 2 * n.axis[k];
        const bool seen = focus.covers(middle, radius);
        const float near = lens > 1 && seen ? lens : 1;
        if (t.level && away < ground_split::reach(t, n.coast, seen, away, near, share, pixel) * float(t.size())) {
            bool all = true;
            for (int i = 0; i < 4; ++i)
                if (!ground_split::hidden(t.child(i), eye)) all &= ready(t.child(i));
            if (all) {
                for (int i = 0; i < 4; ++i)
                    if (!ground_split::hidden(t.child(i), eye)) visit(t.child(i));
                return;
            }
        }
        ++shown;
        if (n.coast && seen) widest = std::max(widest, float(t.cell()) / (away * pixel));
        // A tile that split lies up to one and a half times its width closer
        // than the furthest of its four.
        const float wide = float(Tile{0, ground_split::widest, 0, 0}.size());
        odd += n.coast && t.level < ground_split::widest && away > (ground_split::fine * lens + 1.5f) * wide;
    }
    void next() {
        asked = shown = odd = 0, waits = false, widest = 0;
        for (int face = 0; face < 6; ++face) {
            const Tile whole{face, Planet::levels - 1, 0, 0};
            if (!ground_split::hidden(whole, eye) && ready(whole)) visit(whole);
        }
        share = ground_split::coastShare(share, asked, waits);
        ++frame;
    }
};

int main() {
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
                const auto frames = [&](float share, int count, int& peak, float& least, float& most) {
                    Walk w{tiles, start.toWorld(look->at), {}, 24 / lens.millimeters, 0, 1};
                    w.pixel = w.film / lens.lines, w.lens = std::max(1.f, 1 / w.pixel / 1500), w.share = share;
                    const Vec to = start.toWorld(look->to);
                    w.focus.forward = narrow(unit({to[0] - w.eye[0], to[1] - w.eye[1], to[2] - w.eye[2]}));
                    w.focus.right = QVector3D::crossProduct(w.focus.forward, narrow(unit(w.eye))).normalized();
                    w.focus.down = QVector3D::crossProduct(w.focus.forward, w.focus.right);
                    w.focus.corner = .5f * w.film * std::hypot(1.f, 1833.f / 997);
                    peak = 0, least = 1, most = 0;
                    for (int f = 0; f < count; ++f) {
                        w.next();
                        peak = std::max(peak, w.asked);
                        if (f >= count - 300) least = std::min(least, w.share), most = std::max(most, w.share);
                    }
                    return w;
                };
                int peak = 0, plain = 0;
                float least = 0, most = 0;
                const Walk w = frames(1, 1100, peak, least, most);
                Walk bare = w; // the same without a rule for coasts
                bare.share = 0, bare.next(), plain = bare.asked;
                char line[256];
                std::snprintf(line, sizeof line, "%-32s %4d slots without the rule, %4d with it, %4d at most, share %.2f, coast cells up to %.1f pixels", name.c_str(), plain, w.asked, peak, w.share, w.widest);
                said[i] = line;
                check(least == most, name + ": tiles come to rest");
                if (plain <= ground_split::most) check(w.asked <= ground_split::most && peak <= ground_split::room, name + ": every tile finds a slot");
                else check(w.share == 0, name + ": coasts ask for nothing where there is no room anyway");
                if (std::string(look->name) == "orbit" && lens.millimeters == 30 && lens.lines < 1200) check(w.share == 1 && w.widest < 2.3f, name + ": coasts have cells of 2 pixels");
                check(w.odd == 0, name + ": no coast shows mountains that its surroundings hide");
            }
        });
    for (auto& t : pool) t.join();
    for (const auto& s : said) printf("%s\n", s.c_str());
    if (failures) return printf("%d failed\n", int(failures)), 1;
    printf("ground split ok\n");
}

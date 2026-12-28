#include "land_solids.h"
#include "workers.h"
#include <algorithm>
#include <future>
#include <map>
#include <mutex>

using parametric::Land;
using parametric::Planet;
using Vec = Solids::Vec;

namespace {
using Tile = Planet::Tile;
constexpr int side = Land::cells + 1, parts = 4, part = Land::cells / parts; // pieces along a tile, and cells along a piece
double length(const Vec& a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }
double bend(double x, double z) { return (x * x + z * z) / (2 * Planet::radius); }
uint64_t keyOf(const Tile& t, int piece) { return uint64_t(t.face) << 58 | uint64_t(t.level) << 52 | uint64_t(t.x) << 28 | uint64_t(t.z) << 4 | uint64_t(piece); }
Tile tileOf(uint64_t key) { return {int(key >> 58), int(key >> 52 & 63), int64_t(key >> 28 & 0xffffff), int64_t(key >> 4 & 0xffffff)}; }

struct Made { std::array<std::shared_ptr<const Solids::Piece>, parts * parts> pieces; };

// What pieces are made from. Threads share it, and may outlive who asked.
struct Source {
    Land land;
    std::optional<Planet> planet;
    std::optional<double> density;

    Made make(const Tile& t) const {
        std::vector<QVector3D> point;
        Vec origin;
        struct Tree { QVector3D foot, up; float height, radius; int home; };
        std::vector<Tree> trees;
        bool pendingPosts = false;
        // x and z are from the corner of the tile, and tell which piece it is in.
        const auto stands = [&](uint32_t model, double scale, const QVector3D& foot, const QVector3D& up, double x, double z) {
            const auto* patch = planet ? planet->scatter() : nullptr;
            const auto& m = (patch ? patch->palette() : Land::models())[model];
            const auto home = [&](double x) { return std::clamp(int(x / t.size() * parts), 0, parts - 1); };
            if (m.trunk > 0) trees.push_back({foot, up, float(scale * std::min(14., m.height > 0 ? .6 * m.height : 7.)), float(scale * m.trunk), home(z) * parts + home(x)});
        };
        QVector3D up(0, 1, 0);
        if (planet) {
            // Walkers and ice keep a solid surface. Immersible bodies
            // collide with the seabed and receive a separate liquid force.
            const auto g = density ? planet->ground(t, true) : planet->surface(t, true);
            origin = g.origin;
            for (const auto& p : g.point) point.push_back({p[0], p[1], p[2]});
            up = QVector3D(float(origin[0] / length(origin)), float(origin[1] / length(origin)), float(origin[2] / length(origin)));
            if (t.level == 0)
                for (const auto& p : planet->plants(g, false, &pendingPosts)) {
                    const auto in = Planet::within({origin[0] + p.at[0], origin[1] + p.at[1], origin[2] + p.at[2]}, t);
                    stands(p.model, p.scale, {p.at[0], p.at[1], p.at[2]}, {p.up[0], p.up[1], p.up[2]}, in[0], in[1]);
                }
        } else {
            const Land::Tile flat{0, t.level, t.x, t.z};
            const auto g = land.ground(flat, true);
            origin = {flat.west() + flat.size() / 2, 0, flat.north() + flat.size() / 2};
            for (int j = 0; j < side; ++j)
                for (int i = 0; i < side; ++i) {
                    const double x = flat.west() + i * flat.cell(), z = flat.north() + j * flat.cell();
                    point.push_back({float(x - origin[0]), float(g.height[size_t(j) * side + i] - bend(x, z)), float(z - origin[2])});
                }
            if (t.level == 0)
                for (const auto& p : land.plants(g)) stands(p.model, p.scale, {float(p.x - origin[0]), float(p.y - bend(p.x, p.z)), float(p.z - origin[2])}, up, p.x - flat.west(), p.z - flat.north());
        }
        Made out;
        for (int k = 0; k < parts * parts; ++k) {
            auto piece = std::make_shared<Solids::Piece>();
            piece->origin = origin;
            piece->pendingPosts = pendingPosts;
            const auto add = [&](const QVector3D& p) { piece->corners.push_back({p.x(), p.y(), p.z()}); };
            for (int j = k / parts * part; j < (k / parts + 1) * part; ++j)
                for (int i = k % parts * part; i < (k % parts + 1) * part; ++i) {
                    const auto *a = &point[size_t(j) * side + i], *c = a + side;
                    if (cutOther(a[0], a[1], c[0], c[1], up)) add(a[0]), add(c[0]), add(a[1]), add(a[1]), add(c[0]), add(c[1]);
                    else add(a[0]), add(c[1]), add(a[1]), add(a[0]), add(c[0]), add(c[1]);
                }
            for (const auto& tree : trees) {
                if (tree.home != k) continue;
                const QVector3D foot = tree.foot - .5f * tree.up, top = tree.foot + tree.height * tree.up;
                piece->posts.push_back({{foot.x(), foot.y(), foot.z()}, {top.x(), top.y(), top.z()}, tree.radius});
            }
            out.pieces[size_t(k)] = std::move(piece);
        }
        return out;
    }
};
} // namespace

struct LandSolids::Impl {
    std::shared_ptr<const Source> source;
    std::shared_ptr<Workers> workers = Workers::ground();
    struct Entry { std::shared_future<Made> made; uint64_t used = 0; };
    std::mutex lock;
    std::map<uint64_t, Entry> tiles;
    uint64_t now = 0;
    // Only the physics thread samples liquid. Cache a bounded set of wet
    // cells to avoid resampling terrain on every substep of a bobbing hull.
    std::map<std::array<int64_t,3>,bool> ocean;
    bool openSea(const Vec& surface) {
        if (source->planet->fullSea()) return true;
        std::array<int64_t,3> cell;
        for (int j = 0; j < 3; ++j) cell[j] = std::llround(4*surface[j]);
        const auto found = ocean.find(cell);
        if (found != ocean.end()) return found->second;
        const auto water = source->planet->water({.25*cell[0],.25*cell[1],.25*cell[2]},2,false);
        if (ocean.size() >= Fall::capacity*4) ocean.clear();
        return ocean[cell] = water.wet() && water.level == source->planet->seaLevel();
    }
};

LandSolids::LandSolids(const Land& land, const std::optional<Planet>& planet, double gravity,
                       std::optional<double> seaDensity) : pull(gravity), impl(std::make_unique<Impl>()) {
    if (!planet || planet->frozenSea() || planet->seaLevel() == Planet::none ||
        !(seaDensity.value_or(0) > 0) || !std::isfinite(*seaDensity)) seaDensity.reset();
    impl->source = std::make_shared<Source>(Source{land, planet, seaDensity});
}

std::optional<Solids::Fluid> LandSolids::fluid(const Vec& at, double sigma) const {
    const auto& source = *impl->source;
    if (!source.planet || (!source.density && !liquidDensity)) return {};
    const double radius = length(at);
    if (!(radius > 0) || !std::isfinite(radius)) return {};
    const Vec up{at[0]/radius, at[1]/radius, at[2]/radius};
    const auto& planet = *source.planet;
    int lake = -1;
    double level = planet.seaLevel();
    if (liquidDensity && planet.lakeAt(up) >= 0) {
        // The reach includes dry banks. Require a wet bed at the actual
        // contact, then match the level to a lake within its own reach.
        const auto water = planet.water(up,2,false);
        if (!water.wet()) return {};
        if (water.level != level) {
            lake = planet.lakeAt(up, water.level);
            if (lake < 0) return {};
            level = water.level;
        }
    }
    if (lake < 0 && !source.density) return {};
    const double density = liquidDensity ? liquidDensity(lake) : *source.density;
    if (!(density > 0) || !std::isfinite(density)) return {};
    const double surface = planet.referenceRadius() + level;
    Fluid mean{{surface*up[0],surface*up[1],surface*up[2]}, up, density};
    mean.localIndex = lake;
    auto sample = waves ? waves(up,sigma,radius-surface,lake) : std::nullopt;
    if (!sample && radius > surface + 1.) return {};
    if (lake < 0 && !impl->openSea(mean.surface)) return {};
    if (sample && std::isfinite(sample->height)) {
        Vec normal;
        for (int j = 0; j < 3; ++j) normal[j] = up[j]-sample->slope[j];
        const double n = length(normal);
        if (n > 0 && std::isfinite(n)) {
            for (int j = 0; j < 3; ++j) {
                mean.normal[j] = normal[j]/n;
                mean.surface[j] += sample->height*up[j];
            }
            mean.wave = std::move(sample);
            return mean;
        }
    }
    if (radius > surface + 1.) return {}; // all current hulls fit within 1 m
    return mean;
}
LandSolids::~LandSolids() = default;

void LandSolids::near(const Vec& at, double reach, double size, std::vector<Key>& out) const {
    // Collision reach and requested cell width are physical, tile coordinates stay nominal.
    const auto& planet = impl->source->planet;
    const double scale = planet ? planet->metresPerNominal() : 1.;
    const int level = std::clamp(int(std::floor(std::log2(std::max(size, 1e-3) / (2 * scale)))), 0, 5);
    const double cell = 2. * (1 << level), piece = cell * part;
    const auto add = [&](const Tile& t, double x, double z) {
        const int i = std::clamp(int(x / piece), 0, parts - 1), j = std::clamp(int(z / piece), 0, parts - 1);
        const Key key = keyOf(t, j * parts + i);
        if (std::find(out.begin(), out.end(), key) == out.end()) out.push_back(key);
    };
    // Places closer together than a piece is wide, also across the edges of
    // the faces of a planet.
    const int n = std::max(1, int(std::ceil(reach / (.4 * piece * scale))));
    Vec east{1, 0, 0}, south{0, 0, 1};
    if (impl->source->planet) {
        const double r = length(at);
        const Vec up{at[0] / r, at[1] / r, at[2] / r}, away = std::abs(up[1]) < .9 ? Vec{0, 1, 0} : Vec{1, 0, 0};
        east = {away[1] * up[2] - away[2] * up[1], away[2] * up[0] - away[0] * up[2], away[0] * up[1] - away[1] * up[0]};
        const double l = length(east);
        for (auto& v : east) v /= l;
        south = {east[1] * up[2] - east[2] * up[1], east[2] * up[0] - east[0] * up[2], east[0] * up[1] - east[1] * up[0]};
    }
    for (int j = -n; j <= n; ++j)
        for (int i = -n; i <= n; ++i) {
            Vec p;
            for (size_t k = 0; k < 3; ++k) p[k] = at[k] + reach * (east[k] * i + south[k] * j) / n;
            if (impl->source->planet) {
                const Tile t = Planet::under(p, level);
                const auto [x, z] = Planet::within(p, t);
                add(t, x, z);
            } else {
                const double s = Land::Tile{0, level}.size(), x = p[0] + Land::side / 2, z = p[2] + Land::side / 2;
                if (x < 0 || z < 0 || x >= Land::side || z >= Land::side) continue;
                const Tile t{0, level, int64_t(x / s), int64_t(z / s)};
                add(t, x - double(t.x) * s, z - double(t.z) * s);
            }
        }
}

std::shared_ptr<const Solids::Piece> LandSolids::piece(Key key, bool wait, double far) const {
    auto& m = *impl;
    const uint64_t tile = key & ~uint64_t(15);
    std::shared_future<Made> made;
    {
        std::lock_guard hold(m.lock);
        auto& e = m.tiles[tile];
        // Never initiate a provider request here. Preserve provisional
        // terrain until a completed page is available to rebuild its posts.
        if (e.made.valid() && e.made.wait_for(std::chrono::seconds(0)) == std::future_status::ready &&
            e.made.get().pieces.front()->pendingPosts && m.source->planet->surfaceRegion(tileOf(tile)))
            e.made = {};
        if (!e.made.valid()) {
            auto task = std::make_shared<std::packaged_task<Made()>>([source = m.source, tile] { return source->make(tileOf(tile)); });
            e.made = task->get_future().share();
            if (wait) (*task)();
            else m.workers->add(far, [task] { (*task)(); });
            // The least recently used ones are evicted.
            while (m.tiles.size() > 48) {
                auto oldest = m.tiles.end();
                for (auto it = m.tiles.begin(); it != m.tiles.end(); ++it)
                    if (it->first != tile && it->second.made.wait_for(std::chrono::seconds(0)) == std::future_status::ready &&
                        (oldest == m.tiles.end() || it->second.used < oldest->second.used)) oldest = it;
                if (oldest == m.tiles.end()) break;
                m.tiles.erase(oldest);
            }
        }
        m.tiles[tile].used = ++m.now;
        made = m.tiles[tile].made;
    }
    if (!wait && made.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return nullptr;
    return made.get().pieces[size_t(key & 15)];
}

Vec LandSolids::gravity(const Vec& at) const {
    if (!impl->source->planet) return {0, -pull, 0};
    const double r = length(at);
    return {-pull * at[0] / r, -pull * at[1] / r, -pull * at[2] / r};
}

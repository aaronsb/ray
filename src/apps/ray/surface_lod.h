#pragma once

#include "mesh/mesh.h"
#include <BulletCollision/BroadphaseCollision/btDbvt.h>
#include <array>
#include <btBulletDynamicsCommon.h>
#include <deque>
#include <map>
#include <memory>
#include <unordered_map>

// A single static Bullet object. Only its search detail changes. Contact IDs and
// vertices remain stable when two bodies share a tile or cross a tile boundary.
class SurfaceLod final : public btConcaveShape {
    using Mesh = parametric::Mesh;
    using Bounds = btDbvtVolume;
    // Cold data is just the spatial index into the source. A page holds at
    // most 1024 native triangles or two triangles per occupied 8^3 cell.
    static constexpr unsigned maxFaces = 1024, pageCount = 128;
    struct Page;
    struct Tile {
        Bounds bounds;
        std::vector<uint32_t> records;
        btVector3 origin;
        bool captured = false;
        Page *page = nullptr;
        int part = 0;
    };
    struct Patch {
        Bounds bounds;
        int first = -1;
        bool ready = false;
    };
    struct Face {
        Bounds bounds;
        btVector3 points[3];
        int next;
        uint32_t source;
    };
    struct Page {
        Tile *tile = nullptr;
        Patch patches[64];
        Face faces[maxFaces];
        unsigned used = 0, fine = 0;
        uint64_t last = 0;
        bool referenced = false;
    };
    static_assert(pageCount * sizeof(Page) <= 16 * 1024 * 1024);
    // Bound the contact resolution by the smallest body that can spawn.
    // Cluster globally so the same vertex always lands on the same side of a
    // tile boundary. Keep this mesh fixed throughout the simulation.
    static Mesh cluster(const Mesh &source, float spacing) {
        Mesh result;
        if (spacing <= .08f || source.triangles.size() < 4096)
            return result;
        std::map<std::array<int, 3>, uint32_t> cells;
        std::vector<uint32_t> remap, counts;
        remap.reserve(source.vertices.size());
        auto key = [&](float x) { return int(std::floor(x / spacing)); };
        for (const auto &vertex : source.vertices) {
            auto p = vertex.position;
            auto [it, added] =
                cells.emplace(std::array{key(p.x), key(p.y), key(p.z)}, uint32_t(cells.size()));
            if (added) {
                result.vertices.emplace_back();
                counts.push_back(0);
            }
            auto id = it->second;
            remap.push_back(id);
            auto &v = result.vertices[id].position;
            v = v + (p - v) * (1.f / ++counts[id]);
        }
        for (auto t : source.triangles) {
            auto i = remap[t.v0], j = remap[t.v1], k = remap[t.v2];
            if (i == j || j == k || k == i)
                continue;
            auto a = result.vertices[i].position;
            if (parametric::cross(result.vertices[j].position - a, result.vertices[k].position - a).length() >
                1.e-9f)
                result.triangles.push_back({i, j, k, 0});
        }
        return result;
    }
    Mesh simplified;
    const Mesh &mesh;
    std::deque<Tile> tiles;
    btDbvt tree;
    mutable std::array<std::unique_ptr<Page>, pageCount> ring;
    mutable size_t hand = 0, evicted = 0, generated = 0;
    std::unordered_map<uint64_t, std::vector<uint32_t>> samples;
    Bounds coverage;
    bool indexed = false;
    uint64_t tick = 0;
    const btVector3 unit{1, 1, 1};

    static btVector3 lower(btVector3 a, const btVector3 &b) {
        a.setMin(b);
        return a;
    }
    static btVector3 upper(btVector3 a, const btVector3 &b) {
        a.setMax(b);
        return a;
    }
    btVector3 point(uint32_t i) const {
        const auto &p = mesh.vertices[i].position;
        return {p.x, p.y, p.z};
    }
    Bounds bounds(uint32_t face) const {
        const auto &t = mesh.triangles[face];
        auto a = point(t.v0), b = point(t.v1), c = point(t.v2);
        return Bounds::FromMM(lower(lower(a, b), c), upper(upper(a, b), c));
    }
    static int cell(btScalar x) { return int(std::floor(x / 2)); }
    static uint64_t key(const btVector3 &p) {
        uint64_t result = 0;
        for (int i = 0; i < 3; ++i)
            result = (result << 20) | uint64_t(cell(p[i]) + 524288);
        return result;
    }
    static btVector3 tileOrigin(uint64_t k) {
        btVector3 p;
        for (int i = 2; i >= 0; --i, k >>= 20)
            p[i] = 2 * (int(k & 1048575) - 524288);
        return p;
    }
    static unsigned subcell(btScalar x) { return unsigned(std::clamp(int((x - 2 * cell(x)) * 2), 0, 3)); }
    static unsigned patch(const btVector3 &c) {
        return subcell(c.x()) + 4 * subcell(c.y()) + 16 * subcell(c.z());
    }
    static void append(Page &page, uint32_t id, Bounds b) {
        auto &p = page.patches[patch(b.Center())];
        if (p.first < 0)
            p.bounds = b;
        else
            Merge(p.bounds, b, p.bounds);
        auto &f = page.faces[page.used];
        f.next = p.first;
        f.source = id;
        p.first = int(page.used++);
    }
    // A second chance for recent pages. An actual Bullet query always wins
    // over speculative work, even if every slot was touched this tick.
    Page *prepare(Tile &tile, bool required) const {
        if (!tile.page) {
            for (unsigned attempt = 0; attempt < 2 * pageCount; ++attempt) {
                auto &slot = ring[hand];
                hand = (hand + 1) % pageCount;
                if (!slot)
                    slot.reset(new Page);
                auto &page = *slot;
                if (page.tile) {
                    if (!required && page.last == tick)
                        continue;
                    if (page.referenced) {
                        page.referenced = false;
                        continue;
                    }
                    page.tile->page = nullptr;
                    ++evicted;
                }
                page.tile = &tile;
                tile.page = &page;
                page.used = page.fine = 0;
                for (auto &p : page.patches) {
                    p.first = -1;
                    p.ready = false;
                }
                for (auto id : tile.records) {
                    if (!tile.captured)
                        append(page, id, bounds(id));
                    else {
                        auto low =
                            tile.origin + btVector3(id & 7u, (id >> 3) & 7u, (id >> 6) & 7u) * .25f;
                        auto b = Bounds::FromMM(low, low + btVector3(.25, .25, .25));
                        append(page, id, b);
                        append(page, id | 0x80000000u, b);
                    }
                }
                break;
            }
            if (!tile.page)
                return nullptr;
        }
        tile.page->last = tick;
        tile.page->referenced = true;
        return tile.page;
    }
    void refine(Page &page, Patch &p) const {
        if (p.ready)
            return;
        for (int i = p.first; i >= 0; i = page.faces[i].next) {
            auto &f = page.faces[i];
            auto id = f.source;
            if (!page.tile->captured) {
                const auto &t = mesh.triangles[id];
                f.points[0] = point(t.v0);
                f.points[1] = point(t.v1);
                f.points[2] = point(t.v2);
            } else {
                // A small two-sided surface through the opacity-weighted
                // center. The thinnest Gaussian axis votes for its normal.
                unsigned axis = (id >> 9) & 3u;
                auto a = page.tile->origin + btVector3(id & 7u, (id >> 3) & 7u, (id >> 6) & 7u) * .25f;
                a[axis] += float((id >> 11) & 4095u) * (.25f / 4095);
                btVector3 u(0, 0, 0), v(0, 0, 0);
                u[(axis + 1) % 3] = .25f;
                v[(axis + 2) % 3] = .25f;
                f.points[0] = a;
                f.points[1] = id >> 31 ? a + u + v : a + u;
                f.points[2] = id >> 31 ? a + v : a + u + v;
                ++generated;
            }
            f.bounds = Bounds::FromMM(lower(lower(f.points[0], f.points[1]), f.points[2]),
                                      upper(upper(f.points[0], f.points[1]), f.points[2]));
            ++page.fine;
        }
        p.ready = true;
    }
    template <class F> void visit(const Bounds &box, F fn) const {
        struct Query : btDbvt::ICollide {
            F &callback;
            explicit Query(F &f) : callback(f) {}
            void Process(const btDbvtNode *node) override { callback(*static_cast<Tile *>(node->data)); }
        } query(fn);
        tree.collideTV(tree.m_root, box, query);
    }

  public:
    size_t totalFaces() const { return mesh.triangles.size(); }
    size_t generatedFaces() const { return generated; }
    size_t evictions() const { return evicted; }
    static constexpr size_t capacity() { return pageCount; }
    static constexpr size_t byteLimit() { return pageCount * sizeof(Page); }
    SurfaceLod(const Mesh &source, float scale)
        : simplified(cluster(source, .065f * scale)),
          mesh(simplified.triangles.empty() ? source : simplified) {
        m_shapeType = FAST_CONCAVE_MESH_PROXYTYPE;
        m_collisionMargin = 0;
        std::unordered_map<uint64_t, Tile *> ids;
        for (uint32_t id = 0; id < mesh.triangles.size(); ++id) {
            auto b = bounds(id);
            auto &t = ids[key(b.Center())];
            if (!t || t->records.size() == maxFaces) {
                t = &tiles.emplace_back();
                t->bounds = b;
            }
            Merge(t->bounds, b, t->bounds);
            t->records.push_back(id);
        }
        for (auto &t : tiles)
            tree.insert(t.bounds, &t);
        if (tree.m_root) {
            coverage = tree.m_root->volume;
            tree.optimizeTopDown();
        }
    }
    // Stream compact evidence while the renderer already has the PLY in
    // memory. Prefer the registered mesh inside its crop, including holes.
    void sample(const float *pos, unsigned axis) {
        if (indexed || axis > 2 || !(pos[3] >= .1f && pos[3] <= 1.f))
            return;
        btVector3 p(pos[0], pos[1], pos[2]);
        for (int i = 0; i < 3; ++i)
            if (!(std::abs(p[i]) <= 1.e6f))
                return;
        if (!mesh.triangles.empty() && Intersect(coverage, p))
            return;
        auto k = key(p);
        auto local = (p - tileOrigin(k)) * 4.f;
        auto index = [&](int i) { return unsigned(std::clamp(int(local[i]), 0, 7)); };
        uint32_t voxel = index(0) + 8 * index(1) + 64 * index(2);
        uint32_t depth = uint32_t(std::round((local[axis] - index(axis)) * 4095));
        samples[k].push_back(voxel | (axis << 9) | (depth << 11) | (uint32_t(pos[3] * 255) << 23));
    }
    bool finishSamples() {
        if (indexed)
            return false;
        indexed = true;
        int part = 0;
        for (auto &[k, records] : samples) {
            if (records.size() < 2)
                continue;
            std::sort(records.begin(), records.end(), [](auto a, auto b) { return (a & 511u) < (b & 511u); });
            Tile *tile = nullptr;
            for (size_t i = 0, j; i < records.size(); i = j) {
                const uint32_t cell = records[i] & 511u;
                uint64_t weights[3]{}, sums[3]{};
                for (j = i; j < records.size() && (records[j] & 511u) == cell; ++j) {
                    uint32_t r = records[j], axis = (r >> 9) & 3u, w = r >> 23;
                    weights[axis] += w;
                    sums[axis] += uint64_t(w) * ((r >> 11) & 4095u);
                }
                unsigned axis = std::max_element(weights, weights + 3) - weights;
                if (weights[axis] < 256)
                    continue; // reject single floating splats
                if (!tile) {
                    tile = &tiles.emplace_back();
                    tile->captured = true;
                    tile->part = ++part;
                    tile->origin = tileOrigin(k);
                }
                auto low = tile->origin + btVector3(cell & 7u, (cell >> 3) & 7u, (cell >> 6) & 7u) * .25f;
                auto box = Bounds::FromMM(low, low + btVector3(.25, .25, .25));
                if (tile->records.empty()) tile->bounds = box;
                else Merge(tile->bounds, box, tile->bounds);
                tile->records.push_back(cell | (axis << 9) | (uint32_t(sums[axis] / weights[axis]) << 11));
            }
            if (tile) tree.insert(tile->bounds, tile);
        }
        samples.clear();
        samples.rehash(0);
        if (part)
            tree.optimizeTopDown();
        return part != 0;
    }
    void clear() {
        for (auto &slot : ring) {
            if (slot && slot->tile)
                slot->tile->page = nullptr;
            slot.reset();
        }
        hand = evicted = generated = 0;
    }
    void beginTick() {
        ++tick;
        if (tick % 12)
            return;
        for (auto &slot : ring)
            if (slot && slot->tile && tick - slot->last > 60) {
                slot->tile->page = nullptr;
                slot->tile = nullptr;
            }
    }
    void predict(const btRigidBody &body) {
        if (body.isStaticObject() || !tree.m_root)
            return;
        const auto center = body.getCenterOfMassPosition();
        const auto v = body.getLinearVelocity(), g = body.getGravity();
        const float r = body.getCollisionShape()->getAngularMotionDisc() + .04f;
        // Walk the ballistic arc in time order. Expand each chord by the
        // maximum parabolic deviation |g| dt^2/8. Stop at first support.
        constexpr float dt = .025f;
        const btVector3 pad = btVector3(r, r, r) + g.absolute() * (dt * dt / 8);
        auto a = center;
        for (int step = 1; step <= (body.isActive() ? 12 : 1); ++step) {
            float time = body.isActive() ? step * dt : 0.f;
            auto b = center + v * time + g * (.5f * time * time);
            auto box = Bounds::FromMM(lower(a, b) - pad, upper(a, b) + pad);
            bool contact = false;
            visit(box, [&](Tile &t) {
                auto *page = prepare(t, false);
                if (!page)
                    return;
                for (auto &p : page->patches) {
                    if (p.first < 0 || !Intersect(p.bounds, box))
                        continue;
                    contact = true;
                    if (step <= 3)
                        refine(*page, p);
                }
            });
            if (contact)
                break;
            a = b;
        }
    }
    void processAllTriangles(btTriangleCallback *cb, const btVector3 &lo,
                             const btVector3 &hi) const override {
        const auto box = Bounds::FromMM(lo, hi);
        visit(box, [&](Tile &t) {
            auto *page = prepare(t, true);
            for (auto &p : page->patches) {
                if (p.first < 0 || !Intersect(p.bounds, box))
                    continue;
                refine(*page, p);
                for (int i = p.first; i >= 0; i = page->faces[i].next) {
                    auto &f = page->faces[i];
                    if (!Intersect(f.bounds, box))
                        continue;
                    btVector3 points[]{f.points[0], f.points[1], f.points[2]};
                    int id = t.captured ? int(2 * (f.source & 511u) + (f.source >> 31)) : int(f.source);
                    cb->processTriangle(points, t.part, id);
                }
            }
        });
    }
    size_t fineFaces() const {
        size_t n = 0;
        for (const auto &s : ring)
            if (s && s->tile)
                n += s->fine;
        return n;
    }
    std::vector<float> contactTriangles() const {
        std::vector<float> result;
        result.reserve(9 * fineFaces());
        for (const auto &s : ring) {
            if (!s || !s->tile)
                continue;
            for (const auto &p : s->patches)
                if (p.ready)
                    for (int i = p.first; i >= 0; i = s->faces[i].next)
                        for (const auto &pt : s->faces[i].points)
                            result.insert(result.end(), {pt.x(), pt.y(), pt.z()});
        }
        return result;
    }
    size_t warmTiles() const {
        return std::count_if(ring.begin(), ring.end(), [](auto &s) { return s && s->tile; });
    }
    void getAabb(const btTransform &t, btVector3 &lo, btVector3 &hi) const override {
        auto &b = tree.m_root->volume;
        btTransformAabb(b.Mins(), b.Maxs(), getMargin(), t, lo, hi);
    }
    void setLocalScaling(const btVector3 &v) override { btAssert(v == unit); }
    const btVector3 &getLocalScaling() const override { return unit; }
    void calculateLocalInertia(btScalar, btVector3 &v) const override { v.setZero(); }
    const char *getName() const override { return "Captured surface"; }
};

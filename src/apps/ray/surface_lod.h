#pragma once

#include "mesh/mesh.h"
#include <BulletCollision/BroadphaseCollision/btDbvt.h>
#include <array>
#include <btBulletDynamicsCommon.h>
#include <map>
#include <unordered_map>

// A single static Bullet object. Only its search detail changes. Contact IDs and
// vertices remain stable when two bodies share a tile or cross a tile boundary.
class SurfaceLod final : public btConcaveShape {
    using Mesh = parametric::Mesh;
    using Bounds = btDbvtVolume;
    struct Patch {
        Bounds bounds;
        std::vector<uint32_t> faces;
        std::vector<Bounds> fine;
        uint64_t last = 0;
    };
    struct Tile {
        Bounds bounds;
        std::vector<uint32_t> faces;
        std::vector<Patch> patches;
        uint64_t last = 0;
    };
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
    std::vector<Tile> tiles;
    btDbvt tree;
    mutable std::vector<Tile *> resident;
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
    static unsigned subcell(btScalar x) { return unsigned(std::clamp(int((x - 2 * cell(x)) * 2), 0, 3)); }
    // Cluster by box center but conservatively enclose the complete triangle.
    // Large triangles can reach across many cells and must only be tested once.
    void prepare(Tile &tile) const {
        tile.last = tick;
        if (!tile.patches.empty())
            return;
        resident.push_back(&tile);
        int index[64]{};
        for (auto id : tile.faces) {
            auto b = bounds(id);
            auto c = b.Center();
            int &i = index[subcell(c.x()) + 4 * subcell(c.y()) + 16 * subcell(c.z())];
            if (!i) {
                tile.patches.emplace_back();
                i = int(tile.patches.size());
                tile.patches.back().bounds = b;
            }
            auto &p = tile.patches[i - 1];
            Merge(p.bounds, b, p.bounds);
            p.faces.push_back(id);
        }
    }
    void refine(Patch &p) const {
        p.last = tick;
        if (!p.fine.empty())
            return;
        p.fine.reserve(p.faces.size());
        for (auto id : p.faces)
            p.fine.push_back(bounds(id));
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
    SurfaceLod(const Mesh &source, float scale)
        : simplified(cluster(source, .065f * scale)),
          mesh(simplified.triangles.empty() ? source : simplified) {
        // Use Bullet's generic concave triangle callback, including convex sweeps.
        m_shapeType = FAST_CONCAVE_MESH_PROXYTYPE;
        m_collisionMargin = 0;
        std::unordered_map<uint64_t, size_t> ids;
        for (uint32_t id = 0; id < mesh.triangles.size(); ++id) {
            auto b = bounds(id);
            auto c = b.Center();
            uint64_t key = 0;
            for (int i = 0; i < 3; ++i)
                key = (key << 20) | uint64_t(cell(c[i]) + 524288);
            auto [it, added] = ids.emplace(key, tiles.size());
            if (added) {
                tiles.emplace_back();
                tiles.back().bounds = b;
            }
            auto &t = tiles[it->second];
            Merge(t.bounds, b, t.bounds);
            t.faces.push_back(id);
        }
        for (auto &t : tiles)
            tree.insert(t.bounds, &t);
        tree.optimizeTopDown();
    }
    void clear() {
        for (auto t : resident)
            std::vector<Patch>().swap(t->patches);
        resident.clear();
    }
    void beginTick() {
        ++tick;
        if (tick % 12)
            return;
        resident.erase(std::remove_if(resident.begin(), resident.end(),
                                      [&](Tile *t) {
                                          if (tick - t->last > 60) {
                                              std::vector<Patch>().swap(t->patches);
                                              return true;
                                          }
                                          for (auto &p : t->patches)
                                              if (!p.fine.empty() && tick - p.last > 30)
                                                  std::vector<Bounds>().swap(p.fine);
                                          return false;
                                      }),
                       resident.end());
    }
    void predict(const btRigidBody &body) {
        if (body.isStaticObject())
            return;
        // Keep supports pinned while asleep. Integrate a conservative arc
        // envelope (including the apex) for both lookahead distances.
        auto center = body.getCenterOfMassPosition();
        auto r = body.getCollisionShape()->getAngularMotionDisc() + .04f;
        btVector3 pad(r, r, r);
        auto sweep = [&](float dt) {
            auto v = body.getLinearVelocity() * dt, g = body.getGravity() * (.5f * dt * dt);
            const btVector3 zero(0, 0, 0);
            return Bounds::FromMM(center - pad + lower(v, zero) + lower(g, zero),
                                  center + pad + upper(v, zero) + upper(g, zero));
        };
        auto soon = sweep(body.isActive() ? .075f : 0.f);
        visit(body.isActive() ? sweep(.3f) : soon, [&](Tile &t) {
            prepare(t);
            if (Intersect(t.bounds, soon))
                for (auto &p : t.patches)
                    if (Intersect(p.bounds, soon))
                        refine(p);
        });
    }
    void processAllTriangles(btTriangleCallback *cb, const btVector3 &lo,
                             const btVector3 &hi) const override {
        // Prediction is only a warm-up. A teleport, impulse or CCD sweep can
        // request any cold patch and gets its exact faces synchronously.
        auto box = Bounds::FromMM(lo, hi);
        visit(box, [&](Tile &t) {
            prepare(t);
            for (auto &p : t.patches) {
                if (!Intersect(p.bounds, box))
                    continue;
                refine(p);
                for (size_t i = 0; i < p.faces.size(); ++i) {
                    if (!Intersect(p.fine[i], box))
                        continue;
                    auto id = p.faces[i];
                    const auto &tri = mesh.triangles[id];
                    btVector3 pts[]{point(tri.v0), point(tri.v1), point(tri.v2)};
                    cb->processTriangle(pts, 0, int(id));
                }
            }
        });
    }
    size_t fineFaces() const {
        size_t n = 0;
        for (auto t : resident)
            for (auto &p : t->patches)
                n += p.fine.size();
        return n;
    }
    size_t warmTiles() const { return resident.size(); }
    void getAabb(const btTransform &t, btVector3 &lo, btVector3 &hi) const override {
        auto &b = tree.m_root->volume;
        btTransformAabb(b.Mins(), b.Maxs(), getMargin(), t, lo, hi);
    }
    void setLocalScaling(const btVector3 &v) override { btAssert(v == unit); }
    const btVector3 &getLocalScaling() const override { return unit; }
    void calculateLocalInertia(btScalar, btVector3 &v) const override { v.setZero(); }
    const char *getName() const override { return "Captured surface"; }
};

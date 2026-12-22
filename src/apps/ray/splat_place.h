#pragma once

// Experiment: seed Gaussian samples from scene geometry, with no camera.
// Covers boxes and spheres that stand alone as root shapes.
#include "splat_sweep.h"
#include "csg/csg.h"
#include <functional>
#include <queue>
#include <unordered_set>

struct SplatPlacement {
    using V = QVector3D;
    using Sample = SplatSweep::Sample;
    struct Solid {
        parametric::CSGPrimType type;
        V center, half; // sphere radius in half.x
        V axis[3];      // local axes in world space, as in transforms.glsl
        uint32_t surface, material;

        bool contains(V p) const {
            const V d = p - center;
            if (type == parametric::CSGPrimType::Sphere) return d.lengthSquared() < half.x() * half.x();
            for (int i = 0; i < 3; ++i)
                if (std::abs(V::dotProduct(d, axis[i])) >= half[i]) return false;
            return true;
        }
    };
    std::vector<Solid> solids;

    // False when the scene has geometry this experiment cannot sample.
    bool load(const parametric::CSGScene& scene) {
        using namespace parametric;
        for (uint32_t root : scene.roots()) {
            const auto& node = scene.nodes()[root];
            if (node.type != uint32_t(CSGNodeType::Primitive)) return false;
            const auto& p = scene.primitives()[node.left];
            const auto& t = scene.transforms()[node.left];
            const auto type = CSGPrimType(p.type);
            if (type != CSGPrimType::Box && type != CSGPrimType::Sphere) return false;
            const float cx = std::cos(t.rotX), sx = std::sin(t.rotX), cy = std::cos(t.rotY),
                        sy = std::sin(t.rotY), cz = std::cos(t.rotZ), sz = std::sin(t.rotZ);
            solids.push_back({type, {p.x, p.y, p.z}, V(p.param0, p.param1, p.param2) * t.scale,
                              {{cy*cz, sx*sy*cz + cx*sz, -cx*sy*cz + sx*sz},
                               {-cy*sz, -sx*sy*sz + cx*cz, cx*sy*sz + sx*cz},
                               {sy, -sx*cy, cx*cy}}, root + 2, node.materialId});
        }
        return !solids.empty();
    }

    // True for a point inside, or resting against, another solid.
    bool buried(const Solid& s, V p, V n) const {
        const V outside = p + .002f * n;
        for (const auto& other : solids)
            if (&other != &s && other.contains(outside)) return true;
        return false;
    }

    void generate(float spacing, std::deque<Sample>& out) const {
        out.clear();
        for (const auto& s : solids) {
            auto add = [&](V p, V n, float along, float across, V tangent) {
                if (!buried(s, p, n))
                    out.push_back({p, n, -n, along, s.surface, s.material, tangent, across});
            };
            if (s.type == parametric::CSGPrimType::Sphere) {
                const float r = s.half.x();
                const int count = std::max(16, int(4 * float(M_PI) * r * r / (spacing * spacing)));
                for (int i = 0; i < count; ++i) {
                    const float z = 1 - 2 * (i + .5f) / count, a = i * 2.39996323f;
                    const float h = std::sqrt(std::max(0.f, 1 - z * z));
                    const V n(h * std::cos(a), h * std::sin(a), z);
                    add(s.center + r * n, n, .76f * spacing, .76f * spacing, V());
                }
                continue;
            }
            for (int k = 0; k < 3; ++k)
                for (int sign : {-1, 1}) {
                    const int a = (k + 1) % 3, b = (k + 2) % 3;
                    const int na = std::max(1, int(std::lround(2 * s.half[a] / spacing)));
                    const int nb = std::max(1, int(std::lround(2 * s.half[b] / spacing)));
                    const float ha = 2 * s.half[a] / na, hb = 2 * s.half[b] / nb;
                    // Half opacity falls at 1.177 sigma. In the outer rows,
                    // put it on the edge of the face, half a step away.
                    auto sigma = [](int i, int count, float step) {
                        return (i == 0 || i == count - 1 ? .5f / 1.177f : .76f) * step;
                    };
                    const V n = float(sign) * s.axis[k];
                    for (int j = 0; j < nb; ++j)
                        for (int i = 0; i < na; ++i)
                            add(s.center + s.half[k] * n +
                                    s.half[a] * ((2 * i + 1.f) / na - 1) * s.axis[a] +
                                    s.half[b] * ((2 * j + 1.f) / nb - 1) * s.axis[b], n,
                                sigma(i, na, ha), sigma(j, nb, hb), s.axis[a]);
                }
        }
    }

    // Find the spacing that comes closest to a requested sample count.
    float fit(size_t target, std::deque<Sample>& out) const {
        float spacing = .1f;
        for (int i = 0; i < 5; ++i) {
            generate(spacing, out);
            if (out.empty()) return 0;
            const float ratio = float(out.size()) / target;
            if (std::abs(ratio - 1) < .002f) break;
            if (i < 4) spacing *= std::sqrt(ratio);
        }
        return spacing;
    }

    // Spend the budget where the light changes, much as an image codec keeps
    // detail only in the blocks that have it. Box faces start as coarse
    // patches. The patch whose four quarters differ most, weighted by area,
    // splits first. `shade` returns the display color at each point.
    enum Kind { Shaded, Even, Flat }; // measure detail, keep even spacing, never split
    using Shade = std::function<bool(const std::vector<Sample>&, std::vector<V>&)>;
    struct Face { uint32_t solid; int k, sign, na, nb; };
    struct Patch { uint32_t face; int level, i, j; };
    static constexpr int maxLevel = 7;

    bool refine(size_t target, const std::function<Kind(uint32_t)>& kind, const Shade& shade,
                std::deque<Sample>& out) const {
        const float coarse = 2 * fit(target, out);
        std::deque<Sample> spheres;
        for (const auto& s : out)
            for (const auto& solid : solids)
                if (solid.surface == s.surface && solid.type == parametric::CSGPrimType::Sphere)
                    spheres.push_back(s);
        std::vector<Face> faces;
        auto key = [](const Patch& p) {
            return uint64_t(p.face) << 48 | uint64_t(p.level) << 44 | uint64_t(p.i) << 22 | uint64_t(p.j);
        };
        auto point = [&](const Patch& p, float u, float v, float step) {
            const auto& f = faces[p.face];
            const auto& s = solids[f.solid];
            const int a = (f.k + 1) % 3, b = (f.k + 2) % 3;
            const V n = float(f.sign) * s.axis[f.k];
            const float x = 2 * (p.i + u) / (f.na << p.level) - 1, y = 2 * (p.j + v) / (f.nb << p.level) - 1;
            return Sample{s.center + s.half[f.k] * n + s.half[a] * x * s.axis[a] + s.half[b] * y * s.axis[b],
                          n, -n, step, s.surface, s.material, s.axis[a], step};
        };
        auto area = [&](const Patch& p) {
            const auto& f = faces[p.face];
            const auto& h = solids[f.solid].half;
            return 4 * h[(f.k + 1) % 3] * h[(f.k + 2) % 3] / (float(f.na << p.level) * (f.nb << p.level));
        };
        std::unordered_set<uint64_t> leaves;
        std::priority_queue<std::pair<float, uint64_t>> queue;
        std::vector<Patch> fresh;
        auto unpack = [](uint64_t v) {
            return Patch{uint32_t(v >> 48), int(v >> 44 & 15), int(v >> 22 & 0x3fffff), int(v & 0x3fffff)};
        };
        auto insert = [&](Patch p) { leaves.insert(key(p)); fresh.push_back(p); };
        // Neighboring patches differ by at most one level, so a wide
        // footprint never sits beside a very fine one.
        std::function<void(Patch)> split = [&](Patch p) {
            if (p.level >= maxLevel || !leaves.erase(key(p))) return;
            const auto& f = faces[p.face];
            for (auto [di, dj] : {std::pair{-1, 0}, {1, 0}, {0, -1}, {0, 1}}) {
                const int i = p.i + di, j = p.j + dj;
                if (p.level == 0 || i < 0 || j < 0 || i >= f.na << p.level || j >= f.nb << p.level) continue;
                const Patch wide{p.face, p.level - 1, i >> 1, j >> 1};
                if (leaves.count(key(wide))) split(wide);
            }
            for (int c = 0; c < 4; ++c) insert({p.face, p.level + 1, 2 * p.i + (c & 1), 2 * p.j + (c >> 1)});
        };
        auto measure = [&] {
            std::vector<Sample> points;
            std::vector<Patch> patches;
            for (const auto& p : fresh)
                if (leaves.count(key(p)) && p.level < maxLevel &&
                    kind(solids[faces[p.face].solid].material) == Shaded) {
                    patches.push_back(p);
                    for (int c = 0; c < 4; ++c)
                        points.push_back(point(p, .25f + .5f * (c & 1), .25f + .5f * (c >> 1), 0));
                }
            fresh.clear();
            std::vector<V> color;
            if (!shade(points, color)) return false;
            for (size_t i = 0; i < patches.size(); ++i) {
                V mean;
                int seen = 0;
                bool open[4];
                for (int c = 0; c < 4; ++c) {
                    const auto& q = points[4 * i + c];
                    if ((open[c] = !buried(solids[faces[patches[i].face].solid], q.position, q.normal))) {
                        mean += color[4 * i + c];
                        ++seen;
                    }
                }
                if (!seen) continue;
                mean /= float(seen);
                float detail = 0;
                for (int c = 0; c < 4; ++c)
                    if (open[c]) {
                        const V d = color[4 * i + c] - mean;
                        detail += std::abs(d.x()) + std::abs(d.y()) + std::abs(d.z());
                    }
                queue.push({detail / seen * area(patches[i]), key(patches[i])});
            }
            return true;
        };
        for (uint32_t n = 0; n < solids.size(); ++n) {
            const auto& s = solids[n];
            if (s.type == parametric::CSGPrimType::Sphere) continue;
            for (int k = 0; k < 3; ++k)
                for (int sign : {-1, 1}) {
                    const int na = std::max(1, int(std::lround(2 * s.half[(k + 1) % 3] / coarse)));
                    const int nb = std::max(1, int(std::lround(2 * s.half[(k + 2) % 3] / coarse)));
                    faces.push_back({n, k, sign, na, nb});
                    const uint32_t face = uint32_t(faces.size() - 1);
                    for (int j = 0; j < nb; ++j)
                        for (int i = 0; i < na; ++i) insert({face, 0, i, j});
                    if (kind(s.material) == Even)
                        for (int j = 0; j < nb; ++j)
                            for (int i = 0; i < na; ++i) split({face, 0, i, j});
                }
        }
        if (!measure()) return false;
        while (leaves.size() + spheres.size() < target && !queue.empty() && queue.top().first > 0) {
            // Split in batches, since each one costs a trip to the GPU.
            const size_t room = target - leaves.size() - spheres.size();
            size_t batch = std::max<size_t>(1, std::min(room / 3, leaves.size() / 8));
            while (batch && !queue.empty() && queue.top().first > 0) {
                const auto patch = unpack(queue.top().second);
                queue.pop();
                if (!leaves.count(key(patch))) continue;
                split(patch);
                --batch;
            }
            if (!measure()) return false;
        }
        out = std::move(spheres);
        size_t levels[maxLevel + 1]{};
        for (uint64_t id : leaves) {
            const Patch p = unpack(id);
            const auto& f = faces[p.face];
            const auto& s = solids[f.solid];
            Sample sample = point(p, .5f, .5f, 0);
            if (buried(s, sample.position, sample.normal)) continue;
            // Stay inside the patch wherever the face ends or gets finer.
            auto sigma = [&](int di, int dj, int count, float length) {
                float width = .76f;
                for (int way : {-1, 1}) {
                    const Patch next{p.face, p.level, p.i + way * di, p.j + way * dj};
                    const bool inside = next.i >= 0 && next.j >= 0 && next.i < f.na << p.level &&
                                        next.j < f.nb << p.level;
                    const Patch wide{p.face, p.level - 1, next.i >> 1, next.j >> 1};
                    // Beside finer patches, keep enough overlap to close the
                    // corners. Narrower than this leaves dark pinholes.
                    if (!inside) width = .5f / 1.177f;
                    else if (!leaves.count(key(next)) && !(p.level && leaves.count(key(wide))))
                        width = std::min(width, .62f);
                }
                return width * length / (count << p.level);
            };
            sample.sigma = sigma(1, 0, f.na, 2 * s.half[(f.k + 1) % 3]);
            sample.across = sigma(0, 1, f.nb, 2 * s.half[(f.k + 2) % 3]);
            out.push_back(sample);
            ++levels[p.level];
        }
        printf("Detail placement: %zu samples, patches per level", out.size());
        for (size_t n : levels) printf(" %zu", n);
        printf("\n");
        return true;
    }
};

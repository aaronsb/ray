#pragma once

// Experiment: seed Gaussian samples from scene geometry, with no camera.
// Covers boxes and spheres that stand alone as root shapes.
#include "splat_sweep.h"
#include "csg/csg.h"
#include <array>
#include <functional>
#include <map>
#include <queue>
#include <unordered_map>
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
    // A straight light edge crossing a patch, in units of the patch: points
    // q with dot(q,normal) = offset, where q runs from 0 to 1 on both axes.
    struct Edge { float nx, ny, offset; };
    using Polygon = std::vector<std::array<float, 2>>;

    // Keep the part of a polygon with lo <= dot(q,n) - offset <= hi.
    static Polygon slab(Polygon poly, const Edge& e, float lo, float hi) {
        for (int side : {0, 1}) {
            Polygon next;
            auto inside = [&](const std::array<float, 2>& q) {
                const float d = q[0] * e.nx + q[1] * e.ny - e.offset;
                return side ? hi - d : d - lo;
            };
            for (size_t i = 0; i < poly.size(); ++i) {
                const auto &a = poly[i], &b = poly[(i + 1) % poly.size()];
                const float da = inside(a), db = inside(b);
                if (da >= 0) next.push_back(a);
                if ((da >= 0) != (db >= 0)) {
                    const float t = da / (da - db);
                    next.push_back({a[0] + t * (b[0] - a[0]), a[1] + t * (b[1] - a[1])});
                }
            }
            poly = std::move(next);
        }
        return poly;
    }

    bool refine(size_t target, const std::function<Kind(uint32_t)>& kind, const Shade& shade,
                std::deque<Sample>& out, bool stretch) const {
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
        std::unordered_map<uint64_t, Edge> edges; // leaves drawn as four stretched samples
        auto spent = [&] { return leaves.size() + 3 * edges.size(); };
        std::priority_queue<std::pair<float, uint64_t>> queue;
        std::unordered_map<uint64_t, float> rank; // current score of patches with an edge
        std::vector<Patch> fresh;
        auto unpack = [](uint64_t v) {
            return Patch{uint32_t(v >> 48), int(v >> 44 & 15), int(v >> 22 & 0x3fffff), int(v & 0x3fffff)};
        };
        auto insert = [&](Patch p) { leaves.insert(key(p)); fresh.push_back(p); };
        // Neighboring patches differ by at most one level, so a wide
        // footprint never sits beside a very fine one.
        std::function<void(Patch)> split = [&](Patch p) {
            if (p.level >= maxLevel || !leaves.erase(key(p))) return;
            edges.erase(key(p));
            const auto& f = faces[p.face];
            for (auto [di, dj] : {std::pair{-1, 0}, {1, 0}, {0, -1}, {0, 1}}) {
                const int i = p.i + di, j = p.j + dj;
                if (p.level == 0 || i < 0 || j < 0 || i >= f.na << p.level || j >= f.nb << p.level) continue;
                const Patch wide{p.face, p.level - 1, i >> 1, j >> 1};
                if (leaves.count(key(wide))) split(wide);
            }
            for (int c = 0; c < 4; ++c) insert({p.face, p.level + 1, 2 * p.i + (c & 1), 2 * p.j + (c >> 1)});
        };
        // Look for one clean edge in each high contrast patch. Samples on an
        // 8 x 8 grid separate light from dark, then two bisections across
        // the edge locate it far more finely than the grid does.
        struct Candidate { Patch patch; float detail; };
        std::vector<Candidate> sharp;
        auto brightness = [](const V& c) { return c.x() + c.y() + c.z(); };
        auto findEdges = [&] {
            constexpr int side = 8, cells = side * side;
            std::vector<Sample> points;
            std::vector<V> color;
            for (const auto& c : sharp)
                for (int n = 0; n < cells; ++n)
                    points.push_back(point(c.patch, (n % side + .5f) / side, (n / side + .5f) / side, 0));
            if (!shade(points, color)) return false;
            struct Search { size_t index; float nx, ny, middle, x[2], y[2], lo[2], hi[2], residual; };
            std::vector<Search> found;
            for (size_t i = 0; i < sharp.size(); ++i) {
                const V* c = &color[cells * i];
                const auto& solid = solids[faces[sharp[i].patch.face].solid];
                float low = 1e9f, high = -1e9f;
                bool open = true;
                for (int n = 0; n < cells; ++n) {
                    low = std::min(low, brightness(c[n]));
                    high = std::max(high, brightness(c[n]));
                    open &= !buried(solid, points[cells * i + n].position, points[cells * i + n].normal);
                }
                if (!open) continue;
                const float middle = .5f * (low + high);
                V mean[2];
                float cx[2]{}, cy[2]{}, count[2]{};
                for (int n = 0; n < cells; ++n) {
                    const int k = brightness(c[n]) > middle;
                    mean[k] += c[n];
                    cx[k] += (n % side + .5f) / side;
                    cy[k] += (n / side + .5f) / side;
                    ++count[k];
                }
                if (!count[0] || !count[1]) continue;
                for (int k : {0, 1}) { mean[k] /= count[k]; cx[k] /= count[k]; cy[k] /= count[k]; }
                float residual = 0;
                for (int n = 0; n < cells; ++n) {
                    const V d = c[n] - mean[brightness(c[n]) > middle];
                    residual += (std::abs(d.x()) + std::abs(d.y()) + std::abs(d.z())) / cells;
                }
                const V step = mean[1] - mean[0];
                const float contrast = std::abs(step.x()) + std::abs(step.y()) + std::abs(step.z());
                // A smooth ramp leaves too much behind on both sides.
                if (contrast < .08f || residual > .15f * contrast) continue;
                sharp[i].detail = 2 * contrast * count[0] * count[1] / (cells * cells);
                Search f{i, cx[1] - cx[0], cy[1] - cy[0], middle, {}, {}, {}, {}, residual};
                const float length = std::hypot(f.nx, f.ny);
                if (length < .1f) continue;
                f.nx /= length;
                f.ny /= length;
                float dark = -9, light = 9;
                for (int n = 0; n < cells; ++n) {
                    const float d = (n % side + .5f) / side * f.nx + (n / side + .5f) / side * f.ny;
                    if (brightness(c[n]) > middle) light = std::min(light, d);
                    else dark = std::max(dark, d);
                }
                const float start = .5f * (dark + light);
                for (int k : {0, 1}) { // two probes, a little either side of the patch center
                    const float t = .5f * (f.ny - f.nx) + (k ? .3f : -.3f);
                    f.x[k] = f.ny * t;
                    f.y[k] = -f.nx * t;
                    f.lo[k] = start - .35f;
                    f.hi[k] = start + .35f;
                }
                found.push_back(f);
            }
            auto probe = [&](auto at, std::vector<V>& result) {
                points.clear();
                for (const auto& f : found)
                    for (int k : {0, 1}) {
                        const float d = at(f, k);
                        points.push_back(point(sharp[f.index].patch, f.x[k] + d * f.nx, f.y[k] + d * f.ny, 0));
                    }
                return shade(points, result);
            };
            std::vector<V> first, last;
            if (!probe([](const Search& f, int k) { return f.lo[k]; }, first) ||
                !probe([](const Search& f, int k) { return f.hi[k]; }, last)) return false;
            std::vector<char> valid(found.size());
            for (size_t i = 0; i < found.size(); ++i) {
                valid[i] = true;
                for (int k : {0, 1})
                    valid[i] &= brightness(first[2 * i + k]) <= found[i].middle &&
                                brightness(last[2 * i + k]) > found[i].middle;
            }
            for (int step = 0; step < 8; ++step) {
                std::vector<V> at;
                if (!probe([](const Search& f, int k) { return .5f * (f.lo[k] + f.hi[k]); }, at)) return false;
                for (size_t i = 0; i < found.size(); ++i)
                    for (int k : {0, 1}) {
                        auto& f = found[i];
                        (brightness(at[2 * i + k]) > f.middle ? f.hi[k] : f.lo[k]) = .5f * (f.lo[k] + f.hi[k]);
                    }
            }
            for (size_t i = 0; i < found.size(); ++i) {
                if (!valid[i]) continue;
                const auto& f = found[i];
                float px[2], py[2];
                for (int k : {0, 1}) {
                    const float d = .5f * (f.lo[k] + f.hi[k]);
                    px[k] = f.x[k] + d * f.nx;
                    py[k] = f.y[k] + d * f.ny;
                }
                Edge e{py[0] - py[1], px[1] - px[0], 0};
                const float length = std::hypot(e.nx, e.ny);
                if (length < .1f) continue;
                e.nx /= length;
                e.ny /= length;
                if (e.nx * f.nx + e.ny * f.ny < 0) { e.nx = -e.nx; e.ny = -e.ny; }
                e.offset = e.nx * px[0] + e.ny * py[0];
                // The line must explain the whole grid, or the edge is curved.
                int wrong = 0;
                const V* c = &color[cells * f.index];
                for (int n = 0; n < cells; ++n) {
                    const float d = (n % side + .5f) / side * e.nx + (n / side + .5f) / side * e.ny - e.offset;
                    wrong += std::abs(d) > .04f && (d > 0) != (brightness(c[n]) > f.middle);
                }
                if (wrong) continue;
                const auto& patch = sharp[f.index].patch;
                edges[key(patch)] = e;
                // What stays wrong is the soft rim of the thin samples.
                const float score = (f.residual + .12f * sharp[f.index].detail) * area(patch);
                rank[key(patch)] = score;
                queue.push({score, key(patch)});
            }
            sharp.clear();
            return true;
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
                if (stretch && seen == 4 && detail / seen > .04f) sharp.push_back({patches[i], detail / seen});
            }
            return !stretch || findEdges();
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
        const size_t reserve = stretch ? target / 25 : 0;
        target -= reserve;
        while (spent() + spheres.size() < target && !queue.empty() && queue.top().first > 0) {
            // Split in batches, since each one costs a trip to the GPU.
            const size_t room = target - spent() - spheres.size();
            size_t batch = std::max<size_t>(1, std::min(room / 3, leaves.size() / 8));
            while (batch && !queue.empty() && queue.top().first > 0) {
                const auto [score, id] = queue.top();
                const auto patch = unpack(id);
                queue.pop();
                const auto known = rank.find(id);
                if (!leaves.count(id) || (known != rank.end() && known->second != score)) continue;
                split(patch);
                --batch;
            }
            if (!measure()) return false;
        }
        // An edge that only clips the corner of a patch can slip between its
        // four test points. Follow each edge into the patches around it.
        std::unordered_set<uint64_t> tested;
        for (bool found = stretch; found;) {
            const size_t before = edges.size();
            for (const auto& [id, edge] : edges) {
                const Patch p = unpack(id);
                const auto& f = faces[p.face];
                for (int dj = -1; dj <= 1; ++dj)
                    for (int di = -1; di <= 1; ++di) {
                        const int i = p.i + di, j = p.j + dj;
                        if (i < 0 || j < 0 || i >= f.na << p.level || j >= f.nb << p.level) continue;
                        std::vector<Patch> near{{p.face, p.level, i, j}};
                        if (p.level) near.push_back({p.face, p.level - 1, i >> 1, j >> 1});
                        for (int c = 0; c < 4 && p.level < maxLevel; ++c)
                            near.push_back({p.face, p.level + 1, 2 * i + (c & 1), 2 * j + (c >> 1)});
                        for (const auto& q : near)
                            if (leaves.count(key(q)) && !edges.count(key(q)) && tested.insert(key(q)).second)
                                sharp.push_back({q, 0});
                    }
            }
            if (!findEdges()) return false;
            found = edges.size() > before;
        }
        out = std::move(spheres);
        size_t levels[maxLevel + 1]{};
        // Cover each side of an edge with a thin sample against the edge and
        // a wide one for the rest of the patch.
        auto drawEdge = [&](const Patch& p, const Edge& e) {
            const auto& f = faces[p.face];
            const auto& s = solids[f.solid];
            const int a = (f.k + 1) % 3, b = (f.k + 2) % 3;
            const float w = 2 * s.half[a] / (f.na << p.level), h = 2 * s.half[b] / (f.nb << p.level);
            const Polygon square{{0, 0}, {1, 0}, {1, 1}, {0, 1}};
            constexpr float thin = 1 / 6.f;
            for (float sign : {-1.f, 1.f}) {
                const Edge out_{sign * e.nx, sign * e.ny, sign * e.offset};
                for (bool rim : {true, false}) {
                    const auto poly = rim ? slab(square, out_, 0, thin) : slab(square, out_, .8f * thin, 9);
                    // Moments of the clipped polygon, in world units.
                    double m = 0, mx = 0, my = 0, xx = 0, xy = 0, yy = 0;
                    for (size_t i = 0; i < poly.size(); ++i) {
                        const double x0 = poly[i][0] * w, y0 = poly[i][1] * h;
                        const double x1 = poly[(i + 1) % poly.size()][0] * w, y1 = poly[(i + 1) % poly.size()][1] * h;
                        const double c = x0 * y1 - x1 * y0;
                        m += c / 2;
                        mx += c * (x0 + x1) / 6;
                        my += c * (y0 + y1) / 6;
                        xx += c * (x0 * x0 + x0 * x1 + x1 * x1) / 12;
                        yy += c * (y0 * y0 + y0 * y1 + y1 * y1) / 12;
                        xy += c * (x0 * y1 + 2 * x0 * y0 + 2 * x1 * y1 + x1 * y0) / 24;
                    }
                    if (m < 1e-3 * w * h) continue;
                    mx /= m; my /= m;
                    xx = xx / m - mx * mx; yy = yy / m - my * my; xy = xy / m - mx * my;
                    const double mid = (xx + yy) / 2, spread = std::hypot((xx - yy) / 2, xy);
                    const double turn = .5 * std::atan2(2 * xy, xx - yy);
                    Sample q = point(p, float(mx / w), float(my / h), 0);
                    q.tangent = float(std::cos(turn)) * s.axis[a] + float(std::sin(turn)) * s.axis[b];
                    // A uniform strip has a half width of 1.73 deviations.
                    // These scales put half opacity on the sides of the rim
                    // and let the ends and the wide samples overlap.
                    q.sigma = float((rim ? 2.2 : 1.7) * std::sqrt(mid + spread));
                    q.across = float((rim ? 1.47 : 1.6) * std::sqrt(std::max(1e-12, mid - spread)));
                    out.push_back(q);
                }
            }
        };
        for (uint64_t id : leaves) {
            const Patch p = unpack(id);
            const auto& f = faces[p.face];
            const auto& s = solids[f.solid];
            if (const auto edge = edges.find(id); edge != edges.end()) {
                drawEdge(p, edge->second);
                ++levels[p.level];
                continue;
            }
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
                    else if (edges.count(key(next)) || (p.level && edges.count(key(wide))))
                        width = std::min(width, .5f);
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
        printf(", %zu with an edge\n", edges.size());
        return true;
    }

    // One triangle of a mesh instance in world space.
    // The rim bits mark edges ab, bc and ca that form an outline.
    struct Facet { V a, b, c, normal; uint32_t surface, material, rim = 0, face = 0; };

    // Edges compare by their rounded end points, in either direction.
    struct EdgeHash {
        size_t operator()(const std::array<int, 6>& k) const {
            size_t h = 0;
            for (int v : k) h = (h ^ uint32_t(v)) * 0x9E3779B97F4A7C15ull, h ^= h >> 29;
            return h;
        }
    };
    template<class T> using EdgeMap = std::unordered_map<std::array<int, 6>, T, EdgeHash>;
    static std::array<int, 6> edgeKey(const V& p, const V& q) {
        std::array<int, 3> a, b;
        for (int i = 0; i < 3; ++i) {
            a[i] = int(std::lround(p[i] * 5000));
            b[i] = int(std::lround(q[i] * 5000));
        }
        if (b < a) std::swap(a, b);
        return {a[0], a[1], a[2], b[0], b[1], b[2]};
    }

    // Mark open edges and convex creases. Past those, a footprint shows in
    // front of whatever lies behind. At a concave crease the wall hides it.
    static void findRims(std::vector<Facet>& facets, float bend) {
        EdgeMap<std::vector<uint32_t>> shared;
        auto corner = [](const Facet& f, int i) { return i % 3 == 0 ? f.a : i % 3 == 1 ? f.b : f.c; };
        for (uint32_t i = 0; i < facets.size(); ++i)
            for (int e = 0; e < 3; ++e)
                shared[edgeKey(corner(facets[i], e), corner(facets[i], e + 1))].push_back(4 * i + e);
        size_t rims = 0;
        for (uint32_t i = 0; i < facets.size(); ++i) {
            Facet& f = facets[i];
            for (int e = 0; e < 3; ++e) {
                const V a = corner(f, e), b = corner(f, e + 1);
                V out = V::crossProduct(b - a, f.normal).normalized();
                if (V::dotProduct(out, corner(f, e + 2) - a) > 0) out = -out;
                bool rim = true;
                for (uint32_t other : shared[edgeKey(a, b)]) {
                    if (other / 4 == i) continue;
                    const V d = corner(facets[other / 4], other % 4 + 2) - a;
                    const float fall = std::atan2(-V::dotProduct(d, f.normal), V::dotProduct(d, out));
                    // A second sheet folded back onto this one hides nothing.
                    if (fall < bend && fall > -3.1f) rim = false;
                }
                if (rim) { f.rim |= 1u << e; ++rims; }
            }
        }
        printf("Outlines: %zu of %zu triangle edges\n", rims, 3 * facets.size());
    }

    // Cover triangles by cutting the longest edge in half until each piece is
    // worth one Gaussian, then keep cutting where the light changes. Pieces
    // too small to matter share one sample per patch of accumulated area.
    // Area, mean and spread of many small triangles.
    struct Cluster {
        double area = 0, mean[3]{}, second[6]{};
        V normal;
        uint32_t surface = 0, material = 0;

        void add(const Facet& f, double weight) {
            const V c = (f.a + f.b + f.c) / 3;
            auto spread = [&](const V& d, double w) {
                const double v[3] = {d.x(), d.y(), d.z()};
                for (int i = 0, k = 0; i < 3; ++i) for (int j = i; j < 3; ++j) second[k++] += w * v[i] * v[j];
            };
            for (const V& p : {f.a, f.b, f.c}) spread(p - c, weight / 12);
            spread(c, weight);
            for (int i = 0; i < 3; ++i) mean[i] += weight * c[i];
            area += weight;
            normal += float(weight) * f.normal;
            surface = f.surface;
            material = f.material;
        }
        Sample sample(float widen) const {
            const V c(float(mean[0] / area), float(mean[1] / area), float(mean[2] / area)), n = normal.normalized();
            const V x = V::crossProduct(n, std::abs(n.x()) < .9f ? V(1, 0, 0) : V(0, 1, 0)).normalized();
            const V y = V::crossProduct(n, x);
            auto along = [&](const V& a, const V& b) {
                double sum = 0;
                for (int i = 0, k = 0; i < 3; ++i) for (int j = i; j < 3; ++j, ++k) {
                    const double m = second[k] / area - mean[i] * mean[j] / (area * area);
                    sum += i == j ? a[i] * m * b[i] : (a[i] * b[j] + a[j] * b[i]) * m;
                }
                return float(sum);
            };
            const float xx = along(x, x), xy = along(x, y), yy = along(y, y);
            const float mid = .5f * (xx + yy), lean = std::hypot(.5f * (xx - yy), xy), turn = .5f * std::atan2(2 * xy, xx - yy);
            return {c, n, -n, widen * std::sqrt(std::max(1e-14f, mid + lean)), surface, material,
                    std::cos(turn) * x + std::sin(turn) * y, widen * std::sqrt(std::max(1e-14f, mid - lean))};
        }
    };

    static bool cover(std::vector<Facet>& facets, size_t target, const Shade& shade,
                      std::deque<Sample>& out) {
        // Footprint widths in standard deviations of the area they stand for.
        // Wider ones blur textures, narrower ones leave dark pinholes.
        constexpr float triangle = 1.9f, square = 2.4f;
        constexpr float spill = .25f;     // reach past an ordinary edge, in footprint sizes
        constexpr float bend = .436332f;  // 25 degrees makes a convex crease an outline
        findRims(facets, bend);
        auto areaOf = [](const Facet& f) { return .5f * V::crossProduct(f.b - f.a, f.c - f.a).length(); };
        double total = 0;
        for (const auto& f : facets) total += areaOf(f);
        const float cell = float(4 * total / target); // coarse pieces use a quarter of the budget
        auto longestFirst = [](Facet f) {
            const float ab = (f.b - f.a).lengthSquared(), bc = (f.c - f.b).lengthSquared(),
                        ca = (f.a - f.c).lengthSquared();
            const uint32_t r = f.rim;
            if (bc >= ab && bc >= ca) f = {f.b, f.c, f.a, f.normal, f.surface, f.material, r >> 1 | (r & 1) << 2, f.face};
            else if (ca >= ab) f = {f.c, f.a, f.b, f.normal, f.surface, f.material, r >> 2 | (r & 3) << 1, f.face};
            return f;
        };
        auto halve = [&](Facet f) {
            f = longestFirst(f);
            const V m = .5f * (f.a + f.b);
            return std::pair{Facet{f.a, m, f.c, f.normal, f.surface, f.material, f.rim & 5, f.face},
                             Facet{m, f.b, f.c, f.normal, f.surface, f.material, f.rim & 3, f.face}};
        };
        auto at = [](const Facet& f, float u, float v, float w) {
            const V p = u * f.a + v * f.b + w * f.c;
            return Sample{p, f.normal, -f.normal, 0, f.surface, f.material, V(), 0, f.face};
        };
        std::vector<Facet> pieces;
        // Triangles too small for a Gaussian of their own join the others in
        // the same cube that face the same way.
        const float cube = std::sqrt(cell / 8);
        // The two halves of a quad go the same way.
        std::map<std::array<int, 8>, Cluster> clusters;
        // So do long narrow strips. One Gaussian along such a strip sorts by
        // its center and shows in front of whatever covers its ends.
        auto tiny = [&](const Facet& f) {
            const float length = std::max({(f.b - f.a).length(), (f.c - f.b).length(), (f.a - f.c).length()});
            return areaOf(f) < cell / 16 || (length > 12 * cube && areaOf(f) < .25f * cube * length);
        };
        std::unordered_set<std::array<int, 6>, EdgeHash> split;
        for (const auto& f : facets)
            if (tiny(f)) {
                const Facet g = longestFirst(f);
                split.insert(edgeKey(g.a, g.b));
            }
        for (const auto& f : facets) {
            const float area = areaOf(f);
            const Facet longest = longestFirst(f);
            if (tiny(f) || (area < cell / 8 && split.count(edgeKey(longest.a, longest.b)))) {
                // Cut a long sliver to the size of the cube first. Averaged whole,
                // two of them make a needle that touches neither.
                std::vector<Facet> stack{f};
                while (!stack.empty()) {
                    const Facet g = longestFirst(stack.back());
                    stack.pop_back();
                    if ((g.b - g.a).length() > 1.5f * cube) {
                        const auto [left, right] = halve(g);
                        stack.push_back(left);
                        stack.push_back(right);
                        continue;
                    }
                    const V c = (g.a + g.b + g.c) / 3;
                    clusters[{int(std::floor(c.x() / cube)), int(std::floor(c.y() / cube)), int(std::floor(c.z() / cube)),
                              int(std::lround(g.normal.x())), int(std::lround(g.normal.y())), int(std::lround(g.normal.z())),
                              int(g.surface), int(g.material)}].add(g, areaOf(g));
                }
                continue;
            }
            std::vector<Facet> stack{f};
            while (!stack.empty()) {
                const Facet g = stack.back();
                stack.pop_back();
                if (areaOf(g) <= 1.4f * cell) { pieces.push_back(g); continue; }
                const auto [left, right] = halve(g);
                stack.push_back(left);
                stack.push_back(right);
            }
        }
        // Two pieces that share their longest edge make one four-sided footprint,
        // which covers a flat wall far more evenly than two triangles.
        std::vector<std::array<uint32_t, 2>> footprints;
        const size_t shared = clusters.size();
        for (const auto& [key, cluster] : clusters) out.push_back(cluster.sample(square));
        std::vector<char> alive(pieces.size(), 1);
        auto pair = [&] {
            footprints.clear();
            EdgeMap<uint32_t> waiting;
            for (uint32_t i = 0; i < pieces.size(); ++i) {
                if (!alive[i]) continue;
                const Facet f = longestFirst(pieces[i]);
                if (!(f.rim & 1)) {
                    const auto k = edgeKey(f.a, f.b);
                    const auto found = waiting.find(k);
                    if (found == waiting.end()) { waiting[k] = i; continue; }
                    const Facet& g = pieces[found->second];
                    if (V::dotProduct(f.normal, g.normal) > .995f && f.surface == g.surface && f.material == g.material) {
                        footprints.push_back({found->second, i});
                        waiting.erase(found);
                        continue;
                    }
                }
                footprints.push_back({i, i});
            }
            for (const auto& [k, i] : waiting) footprints.push_back({i, i});
        };
        std::priority_queue<std::pair<float, size_t>> queue;
        size_t count = pieces.size() + shared, measured = 0;
        auto measure = [&] {
            std::vector<Sample> points;
            for (size_t i = measured; i < pieces.size(); ++i) {
                points.push_back(at(pieces[i], 1/3.f, 1/3.f, 1/3.f));
                points.push_back(at(pieces[i], .7f, .15f, .15f));
                points.push_back(at(pieces[i], .15f, .7f, .15f));
                points.push_back(at(pieces[i], .15f, .15f, .7f));
            }
            std::vector<V> color;
            if (!shade(points, color)) return false;
            for (size_t i = measured, k = 0; i < pieces.size(); ++i, k += 4) {
                const V mean = .25f * (color[k] + color[k+1] + color[k+2] + color[k+3]);
                float detail = 0;
                for (int j = 0; j < 4; ++j) {
                    const V d = color[k + j] - mean;
                    detail += .25f * (std::abs(d.x()) + std::abs(d.y()) + std::abs(d.z()));
                }
                // Flat areas still split evenly while the budget lasts.
                queue.push({(detail + 1e-4f) * areaOf(pieces[i]), i});
            }
            measured = pieces.size();
            return true;
        };
        if (!measure()) return false;
        while (!queue.empty() && queue.top().first > 0) {
            size_t used = count;
            if (count >= target) {
                pair();
                used = footprints.size() + shared;
                if (used + target / 100 >= target) break;
            }
            size_t batch = std::max<size_t>(1, std::min(target - used, count / 6));
            for (; batch && !queue.empty() && queue.top().first > 0; --batch) {
                const size_t i = queue.top().second;
                queue.pop();
                alive[i] = 0;
                const auto [left, right] = halve(pieces[i]);
                for (const auto& half : {left, right}) { pieces.push_back(half); alive.push_back(1); }
                ++count;
            }
            if (!measure()) return false;
        }
        pair();
        size_t pairs = 0;
        for (const auto& [first, second] : footprints) {
            const Facet& f = pieces[first];
            const bool both = first != second;
            pairs += both;
            auto s = at(f, 1/3.f, 1/3.f, 1/3.f);
            const float own = areaOf(f), other = both ? areaOf(pieces[second]) : 0;
            if (own + other < 1e-12f) continue;
            const V center = both ? (pieces[second].a + pieces[second].b + pieces[second].c) / 3 : s.position;
            const V middle = (own * s.position + other * center) / (own + other);
            // Shape the footprint from the spread of its area.
            const V x = (f.b - f.a).normalized(), y = V::crossProduct(f.normal, x).normalized();
            float xx = 0, xy = 0, yy = 0;
            struct Outline { V p, q; float slack; };
            const float slack = spill * std::sqrt(own + other);
            std::vector<Outline> outlines;
            for (const Facet* g : {&f, both ? &pieces[second] : static_cast<const Facet*>(nullptr)}) {
                if (!g) continue;
                const float part = (g == &f ? own : other) / (own + other);
                auto spread = [&](const V& d, float weight) {
                    const float u = V::dotProduct(d, x), v = V::dotProduct(d, y);
                    xx += weight * u * u; xy += weight * u * v; yy += weight * v * v;
                };
                const V own = (g->a + g->b + g->c) / 3;
                for (const V& p : {g->a, g->b, g->c}) spread(p - own, part / 12);
                spread(own - middle, part);
                const Facet h = longestFirst(*g); // a pair shares its first edge
                if (!both) outlines.push_back({h.a, h.b, h.rim & 1 ? 0 : slack});
                outlines.push_back({h.b, h.c, h.rim & 2 ? 0 : slack});
                outlines.push_back({h.c, h.a, h.rim & 4 ? 0 : slack});
            }
            s.position = middle;
            const float widen = both ? square * square : triangle * triangle;
            xx *= widen; xy *= widen; yy *= widen;
            // Pull the footprint back at each outline: the side past it moves
            // onto the edge at half opacity and the opposite side stays. At
            // other edges this only stops slivers from reaching far outside.
            float cx = 0, cy = 0;
            for (int pass = 0; pass < 2; ++pass)
                for (const auto& [p, q, past] : outlines) {
                    V out = V::crossProduct(q - p, f.normal).normalized();
                    if (V::dotProduct(out, s.position - p) > 0) out = -out;
                    const float dx = V::dotProduct(out, x), dy = V::dotProduct(out, y);
                    const float gx = xx * dx + xy * dy, gy = xy * dx + yy * dy;
                    const float variance = gx * dx + gy * dy;
                    const float reach = 1.177f * std::sqrt(variance);
                    const float room = V::dotProduct(out, p - s.position) - cx * dx - cy * dy + past;
                    if (reach <= room || variance < 1e-14f) continue;
                    const float keep = std::max(.1f, .5f * (reach + room) / reach);
                    const float shift = (keep - 1) * reach / variance, cut = (1 - keep * keep) / variance;
                    cx += shift * gx; cy += shift * gy;
                    xx -= cut * gx * gx; xy -= cut * gx * gy; yy -= cut * gy * gy;
                }
            s.position += cx * x + cy * y;
            const float mid = .5f * (xx + yy), spread = std::hypot(.5f * (xx - yy), xy);
            const float turn = .5f * std::atan2(2 * xy, xx - yy);
            s.tangent = std::cos(turn) * x + std::sin(turn) * y;
            s.sigma = std::sqrt(mid + spread);
            s.across = std::sqrt(std::max(1e-14f, mid - spread));
            out.push_back(s);
        }
        printf("Triangle placement: %zu triangles, %zu pieces, %zu of them pairs, %zu shared samples\n",
               facets.size(), out.size() - shared, pairs, shared);
        return !out.empty();
    }
};

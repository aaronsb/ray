#pragma once

// Experiment: seed Gaussian samples from scene geometry, with no camera.
// Covers boxes and spheres that stand alone as root shapes.
#include "splat_sweep.h"
#include "csg/csg.h"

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

    void generate(float spacing, std::deque<Sample>& out) const {
        out.clear();
        for (const auto& s : solids) {
            auto add = [&](V p, V n, float along, float across, V tangent) {
                // Drop faces buried in, or resting against, another solid.
                const V outside = p + .002f * n;
                for (const auto& other : solids)
                    if (&other != &s && other.contains(outside)) return;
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
};

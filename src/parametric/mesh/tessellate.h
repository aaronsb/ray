#pragma once

// Load-time tessellation of bicubic Bezier patches into a welded triangle
// mesh. The patch data stays the source of truth: positions come from exact
// Bernstein evaluation, vertices weld across patch seams by quantized
// position, and normals come from the analytic partial derivatives, with an
// averaged-face fallback where the parameterization degenerates (teapot
// poles have collapsed control rows, so dPdu x dPdv vanishes there).

#include "../bezier/patch.h"
#include "../bezier/instance.h"
#include "mesh.h"
#include <cmath>
#include <cstdio>
#include <map>
#include <tuple>
#include <vector>

namespace parametric {

namespace tess_detail {

inline void bernstein(float t, float b[4]) {
    float s = 1.0f - t;
    b[0] = s * s * s;
    b[1] = 3.0f * t * s * s;
    b[2] = 3.0f * t * t * s;
    b[3] = t * t * t;
}

inline void bernsteinDeriv(float t, float d[4]) {
    float s = 1.0f - t;
    d[0] = -3.0f * s * s;
    d[1] = 3.0f * s * s - 6.0f * t * s;
    d[2] = 6.0f * t * s - 3.0f * t * t;
    d[3] = 3.0f * t * t;
}

inline Vec3 evalPatch(const Patch& p, const float bu[4], const float bv[4]) {
    Vec3 sum{0, 0, 0};
    for (int row = 0; row < 4; row++)
        for (int col = 0; col < 4; col++)
            sum = sum + p.at(row, col) * (bv[row] * bu[col]);
    return sum;
}

} // namespace tess_detail

struct TessellationStats {
    size_t vertexCount = 0;
    size_t triangleCount = 0;
    float maxDeviation = 0.0f;   // measured mid-cell chord error
};

// grid = quads per patch side. Adjacent patches sample shared boundary
// curves from identical control points, so the position weld makes the
// seams exact at any density.
inline Mesh tessellatePatches(const std::vector<Patch>& patches, int grid = 16,
                              TessellationStats* stats = nullptr) {
    using namespace tess_detail;

    Mesh mesh;
    const float quant = 1.0f / 1e-4f;
    std::map<std::tuple<long, long, long>, uint32_t> weld;

    auto vertexFor = [&](const Vec3& pos, const Vec3& n, float u, float v) {
        auto key = std::make_tuple(std::lround(pos.x * quant),
                                   std::lround(pos.y * quant),
                                   std::lround(pos.z * quant));
        auto it = weld.find(key);
        if (it != weld.end()) {
            // a later patch may bring a valid normal to a vertex first seen
            // from a degenerate corner
            Vertex& existing = mesh.vertices[it->second];
            if (existing.normal.length() < 0.5f && n.length() > 0.5f)
                existing.normal = n;
            return it->second;
        }
        uint32_t idx = uint32_t(mesh.vertices.size());
        mesh.vertices.push_back({pos, n, u, v});
        weld.emplace(key, idx);
        return idx;
    };

    std::vector<uint32_t> ids(size_t(grid + 1) * (grid + 1));
    float maxDeviation = 0.0f;

    for (const Patch& p : patches) {
        for (int j = 0; j <= grid; j++) {
            float v = float(j) / grid;
            float bv[4], dv[4];
            bernstein(v, bv);
            bernsteinDeriv(v, dv);
            for (int i = 0; i <= grid; i++) {
                float u = float(i) / grid;
                float bu[4], du[4];
                bernstein(u, bu);
                bernsteinDeriv(u, du);

                Vec3 pos = evalPatch(p, bu, bv);
                Vec3 dPdu = evalPatch(p, du, bv);
                Vec3 dPdv = evalPatch(p, bu, dv);
                Vec3 n = cross(dPdu, dPdv);
                float len = n.length();
                n = (len > 1e-6f) ? n * (1.0f / len) : Vec3{0, 0, 0};

                ids[size_t(j) * (grid + 1) + i] = vertexFor(pos, n, u, v);
            }
        }

        for (int j = 0; j < grid; j++) {
            for (int i = 0; i < grid; i++) {
                uint32_t a = ids[size_t(j) * (grid + 1) + i];
                uint32_t b = ids[size_t(j) * (grid + 1) + i + 1];
                uint32_t c = ids[size_t(j + 1) * (grid + 1) + i + 1];
                uint32_t d = ids[size_t(j + 1) * (grid + 1) + i];
                // welded pole cells collapse to repeated ids; skip those
                if (a != b && b != c && a != c) mesh.triangles.push_back({a, b, c, 0});
                if (a != c && c != d && a != d) mesh.triangles.push_back({a, c, d, 0});

                // chord error at the cell center: true surface vs bilinear corners
                float uc = (i + 0.5f) / grid, vc = (j + 0.5f) / grid;
                float buc[4], bvc[4];
                bernstein(uc, buc);
                bernstein(vc, bvc);
                Vec3 truePt = evalPatch(p, buc, bvc);
                Vec3 approx = (mesh.vertices[a].position + mesh.vertices[b].position +
                               mesh.vertices[c].position + mesh.vertices[d].position) * 0.25f;
                float dev = (truePt - approx).length();
                if (dev > maxDeviation) maxDeviation = dev;
            }
        }
    }

    // vertices that never saw a valid analytic normal (poles): average the
    // face normals around them
    std::vector<Vec3> acc(mesh.vertices.size(), Vec3{0, 0, 0});
    for (const auto& t : mesh.triangles) {
        const Vec3& p0 = mesh.vertices[t.v0].position;
        const Vec3& p1 = mesh.vertices[t.v1].position;
        const Vec3& p2 = mesh.vertices[t.v2].position;
        Vec3 fn = cross(p1 - p0, p2 - p0);
        acc[t.v0] = acc[t.v0] + fn;
        acc[t.v1] = acc[t.v1] + fn;
        acc[t.v2] = acc[t.v2] + fn;
    }
    for (size_t i = 0; i < mesh.vertices.size(); i++) {
        if (mesh.vertices[i].normal.length() < 0.5f)
            mesh.vertices[i].normal = acc[i].normalized();
    }

    if (stats) {
        stats->vertexCount = mesh.vertices.size();
        stats->triangleCount = mesh.triangles.size();
        stats->maxDeviation = maxDeviation;
    }
    return mesh;
}

// CPU mirror of rotateXYZ in transforms.glsl: X, then Y, then Z
inline Vec3 rotateXYZ(const Vec3& v, float rx, float ry, float rz) {
    float cx = std::cos(rx), sx = std::sin(rx);
    float cy = std::cos(ry), sy = std::sin(ry);
    float cz = std::cos(rz), sz = std::sin(rz);
    Vec3 a{v.x, cx * v.y - sx * v.z, sx * v.y + cx * v.z};
    Vec3 b{cy * a.x + sy * a.z, a.y, -sy * a.x + cy * a.z};
    return {cz * b.x - sz * b.y, sz * b.x + cz * b.y, b.z};
}

// Bake instance transforms into world-space vertices, one mesh copy per
// instance, materialId carried on each triangle.
inline void bakeMeshInstances(const Mesh& mesh,
                              const std::vector<BezierInstance>& instances,
                              std::vector<GPUVertex>& outVerts,
                              std::vector<GPUTriangle>& outTris) {
    for (const auto& inst : instances) {
        uint32_t base = uint32_t(outVerts.size());
        for (const auto& v : mesh.vertices) {
            Vec3 pos = rotateXYZ(v.position * inst.scale, inst.rotX, inst.rotY, inst.rotZ);
            pos = pos + Vec3{inst.posX, inst.posY, inst.posZ};
            Vec3 n = rotateXYZ(v.normal, inst.rotX, inst.rotY, inst.rotZ);
            outVerts.push_back({pos.x, pos.y, pos.z, n.x, n.y, n.z, v.u, v.v});
        }
        for (const auto& t : mesh.triangles) {
            outTris.push_back({t.v0 + base, t.v1 + base, t.v2 + base, inst.materialId});
        }
    }
}

} // namespace parametric

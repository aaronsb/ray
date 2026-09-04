#pragma once

// BVH over world-space triangles, sharing the GPU BVHNode layout with the
// Bezier patch BVH so the shader traversal loop stays identical. Triangles
// are emitted in leaf order, so leaves index the triangle buffer directly
// with no indirection array.

#include "../bezier/bvh.h"
#include "mesh.h"
#include <algorithm>
#include <vector>

namespace parametric {

struct TriBVH {
    std::vector<BVHNode> nodes;
    std::vector<GPUTriangle> orderedTris;
};

class TriBVHBuilder {
public:
    TriBVH build(const std::vector<GPUVertex>& verts,
                 const std::vector<GPUTriangle>& tris) {
        TriBVH out;
        if (tris.empty()) return out;

        m_bounds.resize(tris.size());
        m_indices.resize(tris.size());
        for (size_t i = 0; i < tris.size(); i++) {
            m_indices[i] = uint32_t(i);
            AABB b;
            const GPUTriangle& t = tris[i];
            for (uint32_t vi : {t.v0, t.v1, t.v2}) {
                const GPUVertex& v = verts[vi];
                b.expand(Vec3{v.px, v.py, v.pz});
            }
            m_bounds[i] = b;
        }

        m_nodes.clear();
        m_nodes.reserve(tris.size() * 2);
        buildRecursive(0, uint32_t(tris.size()));

        out.nodes = std::move(m_nodes);
        out.orderedTris.reserve(tris.size());
        for (uint32_t idx : m_indices) out.orderedTris.push_back(tris[idx]);
        return out;
    }

private:
    static constexpr uint32_t MAX_LEAF_TRIS = 4;
    static constexpr float AABB_EPSILON = 1e-4f;

    std::vector<AABB> m_bounds;
    std::vector<uint32_t> m_indices;
    std::vector<BVHNode> m_nodes;

    uint32_t buildRecursive(uint32_t start, uint32_t count) {
        uint32_t nodeIdx = uint32_t(m_nodes.size());
        m_nodes.push_back({});

        AABB bounds;
        for (uint32_t i = 0; i < count; i++)
            bounds.expand(m_bounds[m_indices[start + i]]);

        m_nodes[nodeIdx].minX = bounds.min.x - AABB_EPSILON;
        m_nodes[nodeIdx].minY = bounds.min.y - AABB_EPSILON;
        m_nodes[nodeIdx].minZ = bounds.min.z - AABB_EPSILON;
        m_nodes[nodeIdx].maxX = bounds.max.x + AABB_EPSILON;
        m_nodes[nodeIdx].maxY = bounds.max.y + AABB_EPSILON;
        m_nodes[nodeIdx].maxZ = bounds.max.z + AABB_EPSILON;

        if (count <= MAX_LEAF_TRIS) {
            m_nodes[nodeIdx].leftOrFirst = start;
            m_nodes[nodeIdx].rightOrCount = count | 0x80000000u;
            return nodeIdx;
        }

        float ex = bounds.max.x - bounds.min.x;
        float ey = bounds.max.y - bounds.min.y;
        float ez = bounds.max.z - bounds.min.z;
        int axis = 0;
        if (ey > ex && ey > ez) axis = 1;
        else if (ez > ex) axis = 2;

        std::sort(m_indices.begin() + start, m_indices.begin() + start + count,
                  [&](uint32_t a, uint32_t b) {
                      const AABB& ba = m_bounds[a];
                      const AABB& bb = m_bounds[b];
                      float ca = (axis == 0) ? (ba.min.x + ba.max.x)
                               : (axis == 1) ? (ba.min.y + ba.max.y)
                                             : (ba.min.z + ba.max.z);
                      float cb = (axis == 0) ? (bb.min.x + bb.max.x)
                               : (axis == 1) ? (bb.min.y + bb.max.y)
                                             : (bb.min.z + bb.max.z);
                      return ca < cb;
                  });

        uint32_t mid = count / 2;
        uint32_t leftChild = buildRecursive(start, mid);
        uint32_t rightChild = buildRecursive(start + mid, count - mid);
        m_nodes[nodeIdx].leftOrFirst = leftChild;
        m_nodes[nodeIdx].rightOrCount = rightChild;
        return nodeIdx;
    }
};

} // namespace parametric

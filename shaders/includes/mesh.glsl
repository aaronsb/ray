// Tessellated mesh geometry: world-space triangles in BVH leaf order.
// Shared by ray.comp (eye pass) and caustics.comp (photon pass).
//
// Meshes live in their own local space; each instance carries the affine
// matrices to and from world space plus the root of its mesh's BVH subtree.
//
// Before including, declare the BVHNode struct and define the set-0 bindings:
//   MESH_VERTEX_BINDING, MESH_TRI_BINDING, MESH_BVH_BINDING, MESH_INSTANCE_BINDING

#ifndef MESH_GLSL
#define MESH_GLSL

// Vertex layout matches CPU GPUVertex: px,py,pz,nx | ny,nz,u,v
struct MeshVertex {
    vec4 posNx;
    vec4 nyzUV;
};

struct MeshTriangle {
    uint v0, v1, v2, materialId;
};

layout(std430, set = 0, binding = MESH_VERTEX_BINDING) readonly buffer MeshVertexBuffer {
    MeshVertex meshVerts[];
};

// Leaves index this buffer directly
layout(std430, set = 0, binding = MESH_TRI_BINDING) readonly buffer MeshTriBuffer {
    MeshTriangle meshTris[];
};

layout(std430, set = 0, binding = MESH_BVH_BINDING) readonly buffer MeshBVHBuffer {
    BVHNode meshBVHNodes[];
};

// Must match CPU GPUMeshInstance (transform.h): two 3x4 row-major matrices
struct MeshInstance {
    vec4 w2l0, w2l1, w2l2;  // localFromWorld rows
    vec4 l2w0, l2w1, l2w2;  // worldFromLocal rows
    uint rootNode;
    uint materialId;
    uint _pad0, _pad1;
};

layout(std430, set = 0, binding = MESH_INSTANCE_BINDING) readonly buffer MeshInstanceBuffer {
    MeshInstance meshInstances[];
};

bool meshIsLeaf(uint nodeIdx) {
    return (meshBVHNodes[nodeIdx].rightOrCount & 0x80000000u) != 0u;
}

uint meshTriCount(uint nodeIdx) {
    return meshBVHNodes[nodeIdx].rightOrCount & 0x7FFFFFFFu;
}

bool meshHitAABB(vec3 bmin, vec3 bmax, vec3 ro, vec3 rd, float tMin, float tMax) {
    vec3 invD = 1.0 / rd;
    vec3 t0 = (bmin - ro) * invD;
    vec3 t1 = (bmax - ro) * invD;
    vec3 tNear = min(t0, t1);
    vec3 tFar = max(t0, t1);
    float tEnter = max(max(tNear.x, tNear.y), max(tNear.z, tMin));
    float tExit = min(min(tFar.x, tFar.y), min(tFar.z, tMax));
    return tEnter <= tExit;
}

// Moller-Trumbore with analytic vertex normals, barycentric-interpolated
bool hitMeshTriangle(uint triIdx, vec3 ro, vec3 rd, float tMin, float tMax,
                     out float t, out vec3 n, out uint matId) {
    MeshTriangle tri = meshTris[triIdx];
    MeshVertex mv0 = meshVerts[tri.v0];
    MeshVertex mv1 = meshVerts[tri.v1];
    MeshVertex mv2 = meshVerts[tri.v2];

    vec3 e1 = mv1.posNx.xyz - mv0.posNx.xyz;
    vec3 e2 = mv2.posNx.xyz - mv0.posNx.xyz;
    vec3 pv = cross(rd, e2);
    float det = dot(e1, pv);
    if (abs(det) < 1e-9) return false;
    float invDet = 1.0 / det;

    vec3 tv = ro - mv0.posNx.xyz;
    float u = dot(tv, pv) * invDet;
    if (u < 0.0 || u > 1.0) return false;
    vec3 qv = cross(tv, e1);
    float v = dot(rd, qv) * invDet;
    if (v < 0.0 || u + v > 1.0) return false;
    float tt = dot(e2, qv) * invDet;
    if (tt < tMin || tt > tMax) return false;

    vec3 n0 = vec3(mv0.posNx.w, mv0.nyzUV.x, mv0.nyzUV.y);
    vec3 n1 = vec3(mv1.posNx.w, mv1.nyzUV.x, mv1.nyzUV.y);
    vec3 n2 = vec3(mv2.posNx.w, mv2.nyzUV.x, mv2.nyzUV.y);
    t = tt;
    n = normalize(n0 * (1.0 - u - v) + n1 * u + n2 * v);
    matId = tri.materialId;
    return true;
}

// Reuse one private stack across sequential, inlined mesh queries.
uint meshBVHStack[32];

// Closest triangle hit within one instance's BVH subtree, in local space.
// The ray parameter t is shared with world space because the local direction
// keeps the world direction's scale (it is not renormalized).
bool hitMeshSubtree(uint rootNode, vec3 ro, vec3 rd, float tMin, float tMax,
                    out float hitT, out vec3 hitN) {
    bool hit = false;
    float closestT = tMax;

    int stackPtr = 0;
    meshBVHStack[stackPtr++] = rootNode;

    while (stackPtr > 0) {
        uint nodeIdx = meshBVHStack[--stackPtr];
        BVHNode node = meshBVHNodes[nodeIdx];

        vec3 aabbMin = vec3(node.minX, node.minY, node.minZ);
        vec3 aabbMax = vec3(node.maxX, node.maxY, node.maxZ);
        if (!meshHitAABB(aabbMin, aabbMax, ro, rd, tMin, closestT)) {
            continue;
        }

        if (meshIsLeaf(nodeIdx)) {
            uint first = node.leftOrFirst;
            uint count = meshTriCount(nodeIdx);
            for (uint i = 0; i < count; i++) {
                float t;
                vec3 n;
                uint matId;
                if (hitMeshTriangle(first + i, ro, rd, tMin, closestT, t, n, matId)) {
                    hit = true;
                    closestT = t;
                    hitT = t;
                    hitN = n;
                }
            }
        } else {
            meshBVHStack[stackPtr++] = node.rightOrCount;
            meshBVHStack[stackPtr++] = node.leftOrFirst;
        }
    }

    return hit;
}

// Closest triangle hit over every mesh instance, in world space.
// numNodes == 0 means no mesh is loaded.
bool hitMeshesRay(vec3 ro, vec3 rd, float tMin, float tMax, uint numNodes,
                  out float hitT, out vec3 hitN, out uint hitMatId, out uint hitInstance) {
    if (numNodes == 0u) return false;

    bool hit = false;
    float closestT = tMax;

    uint numInstances = uint(meshInstances.length());
    for (uint i = 0u; i < numInstances; i++) {
        MeshInstance inst = meshInstances[i];
        if (inst.rootNode == 0xffffffffu) break; // End of live physics instances

        vec4 roH = vec4(ro, 1.0);
        vec3 lo = vec3(dot(inst.w2l0, roH), dot(inst.w2l1, roH), dot(inst.w2l2, roH));
        vec3 ld = vec3(dot(inst.w2l0.xyz, rd), dot(inst.w2l1.xyz, rd), dot(inst.w2l2.xyz, rd));

        float t;
        vec3 n;
        if (hitMeshSubtree(inst.rootNode, lo, ld, tMin, closestT, t, n)) {
            hit = true;
            closestT = t;
            hitT = t;
            // Rotation plus uniform scale: the normal only needs renormalizing
            hitN = normalize(vec3(dot(inst.l2w0.xyz, n), dot(inst.l2w1.xyz, n), dot(inst.l2w2.xyz, n)));
            hitMatId = inst.materialId;
            hitInstance = i;
        }
    }

    return hit;
}

bool hitMeshesRay(vec3 ro, vec3 rd, float tMin, float tMax, uint numNodes,
                  out float hitT, out vec3 hitN, out uint hitMatId) {
    uint ignored;
    return hitMeshesRay(ro,rd,tMin,tMax,numNodes,hitT,hitN,hitMatId,ignored);
}
#endif // MESH_GLSL

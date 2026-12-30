// Local meshes shared by camera and photon rays. Declare tlas and the four
// MESH_*_BINDING constants before including this file.
#ifndef MESH_GLSL
#define MESH_GLSL
#include "slab.glsl"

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

layout(std430, set = 0, binding = MESH_TRI_BINDING) readonly buffer MeshTriBuffer {
    MeshTriangle meshTris[];
};

struct MeshBounds {
    vec3 low;
    uint firstTriangle;
    vec3 high;
    uint triangleCount;
};
layout(std430, set = 0, binding = MESH_BOUNDS_BINDING) readonly buffer MeshBoundsBuffer {
    MeshBounds meshBounds[];
};

// Must match CPU GPUMeshInstance (transform.h): two 3x4 row-major matrices
struct MeshInstance {
    vec4 w2l0, w2l1, w2l2;  // localFromWorld rows
    vec4 l2w0, l2w1, l2w2;  // worldFromLocal rows
    uint meshId;
    uint materialId;
    uint flags;   // 1 selected, 2 moves, 4 has Gaussians placed on it, 8 land with colors at its corners, 16 a plant, 32 falling body, 64 in motion, and from bit 8 up its tile
    uint changedPose;
};

layout(std430, set = 0, binding = MESH_INSTANCE_BINDING) readonly buffer MeshInstanceBuffer {
    MeshInstance meshInstances[];
};

#ifdef MESH_CUTOUTS
bool cutAway(uint face, vec2 at); // image_texture.glsl
#endif

// The direction retains its scale, so t is the same in world and local space.
// Masks apply only where the triangles carry their own scene materials.
bool hitLocalMesh(uint meshId, bool ownMaterials, vec3 ro, vec3 rd, float tMin, float tMax,
                  out float hitT, out vec3 hitN, out uint face) {
    MeshBounds bounds = meshBounds[meshId];
    if (bounds.triangleCount == 0u) return false;
    rayQueryEXT query;
    rayQueryInitializeEXT(query, tlas, gl_RayFlagsNoneEXT, 2u << (meshId % 7u), ro, tMin, rd, tMax);
    while (rayQueryProceedEXT(query)) {
        // Candidates come from assets that share mask bits or have holes.
        if (rayQueryGetIntersectionInstanceCustomIndexEXT(query, false) != meshId) continue;
#ifdef MESH_CUTOUTS
        if (ownMaterials && cutAway(bounds.firstTriangle + rayQueryGetIntersectionPrimitiveIndexEXT(query, false),
                                    rayQueryGetIntersectionBarycentricsEXT(query, false))) continue;
#endif
        rayQueryConfirmIntersectionEXT(query);
    }
    if (rayQueryGetIntersectionTypeEXT(query, true) != gl_RayQueryCommittedIntersectionTriangleEXT)
        return false;

    hitT = rayQueryGetIntersectionTEXT(query, true);
    vec2 uv = rayQueryGetIntersectionBarycentricsEXT(query, true);
    face = bounds.firstTriangle + rayQueryGetIntersectionPrimitiveIndexEXT(query, true);
    MeshTriangle tri = meshTris[face];
    MeshVertex a = meshVerts[tri.v0], b = meshVerts[tri.v1], c = meshVerts[tri.v2];
    vec3 na = vec3(a.posNx.w, a.nyzUV.xy);
    vec3 nb = vec3(b.posNx.w, b.nyzUV.xy);
    vec3 nc = vec3(c.posNx.w, c.nyzUV.xy);
    hitN = normalize(na * (1. - uv.x - uv.y) + nb * uv.x + nc * uv.y);
    return true;
}

bool hitLocalMesh(uint meshId, vec3 ro, vec3 rd, float tMin, float tMax,
                  out float hitT, out vec3 hitN, out uint face) {
    return hitLocalMesh(meshId,false,ro,rd,tMin,tMax,hitT,hitN,face);
}

bool hitLocalMesh(uint meshId, vec3 ro, vec3 rd, float tMin, float tMax,
                  out float hitT, out vec3 hitN) {
    uint unused;
    return hitLocalMesh(meshId,ro,rd,tMin,tMax,hitT,hitN,unused);
}

#ifdef MESH_WORLD_TREE
// Instances the next rays may meet: 1 at rest, 2 moving, 4 drawn as triangles,
// 8 ground, 16 falling bodies, 32 authored meshes on land (recordWorldTree).
// Most of the time nothing falls, and
// the shader for that knows nothing of bodies. The parts for them would make it
// slower even where they do nothing.
#ifdef BODY_PASS
const bool bodies = true;
#else
layout(constant_id = 13) const bool bodies = true;
#endif
const uint allMeshes = bodies ? 19u : 3u, heldMeshes = 3u, bodyMeshes = bodies ? 16u : 0u;
const uint authoredMeshes = 32u;
#include "tile_dither.glsl"
vec2 tilePixel = vec2(0.);
uint meshMask = allMeshes;
uint seenMeshes = allMeshes; // for paths. Without bodies in passes that keep light, since these move on

// The same through one hardware tree over all instances. Scenes with many
// copies need it, since the loop below visits every one.
bool hitWorldTree(vec3 ro, vec3 rd, float tMin, float tMax,
                  out float hitT, out vec3 hitN, out uint hitMatId, out uint hitInstance, out uint hitFace) {
    uint mask = meshMask;
#ifdef SKIP_MOVING
    if (SKIP_MOVING) mask = 1u;
#endif
    rayQueryEXT query;
    rayQueryInitializeEXT(query, worldTree, gl_RayFlagsNoneEXT, mask, ro, tMin, rd, tMax);
    while (rayQueryProceedEXT(query)) {
        // During a terrain handoff only the camera sees both levels. The
        // parent carries mask 4 alone. All other rays see the ordinary cut.
        if ((mask & 4u) != 0u) {
            uint lod = rayQueryGetIntersectionInstanceShaderBindingTableRecordOffsetEXT(query,false);
            if (lod != 0u) {
                bool parent = (lod & 256u) != 0u;
                if ((tileSample(tilePixel)*255. < float(lod & 255u)) != parent) continue;
            }
        }
        MeshInstance inst = meshInstances[rayQueryGetIntersectionInstanceCustomIndexEXT(query, false)];
#ifdef MESH_CUTOUTS
        if (inst.materialId == 0xffffffffu &&
            cutAway(meshBounds[inst.meshId].firstTriangle + rayQueryGetIntersectionPrimitiveIndexEXT(query, false),
                    rayQueryGetIntersectionBarycentricsEXT(query, false))) continue;
#endif
        rayQueryConfirmIntersectionEXT(query);
    }
    if (rayQueryGetIntersectionTypeEXT(query, true) != gl_RayQueryCommittedIntersectionTriangleEXT) return false;
    hitT = rayQueryGetIntersectionTEXT(query, true);
    hitInstance = rayQueryGetIntersectionInstanceCustomIndexEXT(query, true);
    MeshInstance inst = meshInstances[hitInstance];
    vec2 uv = rayQueryGetIntersectionBarycentricsEXT(query, true);
    hitFace = meshBounds[inst.meshId].firstTriangle + rayQueryGetIntersectionPrimitiveIndexEXT(query, true);
    MeshTriangle tri = meshTris[hitFace];
    MeshVertex a = meshVerts[tri.v0], b = meshVerts[tri.v1], c = meshVerts[tri.v2];
    vec3 n = vec3(a.posNx.w, a.nyzUV.xy)*(1.-uv.x-uv.y) + vec3(b.posNx.w, b.nyzUV.xy)*uv.x + vec3(c.posNx.w, c.nyzUV.xy)*uv.y;
    hitN = normalize(vec3(dot(inst.l2w0.xyz, n), dot(inst.l2w1.xyz, n), dot(inst.l2w2.xyz, n)));
    hitMatId = inst.materialId;
    if (hitMatId == 0xffffffffu) {
        hitMatId = tri.materialId;
        if (dot(hitN,rd) > 0.) hitN = -hitN;
    }
    return true;
}
#endif

// Closest triangle hit over every mesh instance, in world space.
// numMeshes == 0 means no mesh is loaded.
bool hitMeshesRay(vec3 ro, vec3 rd, float tMin, float tMax, uint numMeshes,
                  out float hitT, out vec3 hitN, out uint hitMatId, out uint hitInstance, out uint hitFace) {
    if (numMeshes == 0u) return false;
#ifdef MESH_WORLD_TREE
    if (manyInstances) return hitWorldTree(ro,rd,tMin,tMax,hitT,hitN,hitMatId,hitInstance,hitFace);
#endif

    bool hit = false;
    float closestT = tMax;

    uint numInstances = uint(meshInstances.length());
#ifdef MESH_INSTANCES
    numInstances = min(numInstances, MESH_INSTANCES); // the plants of a land come after these
#endif
    for (uint i = 0u; i < numInstances; i++) {
        MeshInstance inst = meshInstances[i];
        if (inst.meshId == 0xffffffffu) break; // End of live physics instances
#ifdef SKIP_MOVING
        if (SKIP_MOVING && (inst.flags & 2u) != 0u) continue;
#endif

        vec4 roH = vec4(ro, 1.0);
        vec3 lo = vec3(dot(inst.w2l0, roH), dot(inst.w2l1, roH), dot(inst.w2l2, roH));
        vec3 ld = vec3(dot(inst.w2l0.xyz, rd), dot(inst.w2l1.xyz, rd), dot(inst.w2l2.xyz, rd));

        float t;
        vec3 n;
        // Cull in local space before launching a hardware traversal. Most
        // camera and projector rays miss the small objects in a display case.
        MeshBounds bounds = meshBounds[inst.meshId];
        float pad = placeRounding(vec3(inst.w2l0.w,inst.w2l1.w,inst.w2l2.w));
        if (!hitAABB(bounds.low - pad, bounds.high + pad, lo, ld, tMin, closestT)) continue;
        uint face;
        if (hitLocalMesh(inst.meshId, inst.materialId == 0xffffffffu, lo, ld, tMin, closestT, t, n, face)) {
            hitFace = face;
            hit = true;
            closestT = t;
            hitT = t;
            // Rotation plus uniform scale: the normal only needs renormalizing
            hitN = normalize(vec3(dot(inst.l2w0.xyz, n), dot(inst.l2w1.xyz, n), dot(inst.l2w2.xyz, n)));
            hitMatId = inst.materialId;
            if (hitMatId == 0xffffffffu) {
                // Materials from the file. These surfaces are often single
                // sheets, so shade whichever side the ray meets.
                hitMatId = meshTris[face].materialId;
                if (dot(hitN,rd) > 0.) hitN = -hitN;
            }
            hitInstance = i;
        }
    }

    return hit;
}

bool hitMeshesRay(vec3 ro, vec3 rd, float tMin, float tMax, uint numMeshes,
                  out float hitT, out vec3 hitN, out uint hitMatId, out uint hitInstance) {
    uint unused;
    return hitMeshesRay(ro,rd,tMin,tMax,numMeshes,hitT,hitN,hitMatId,hitInstance,unused);
}

bool hitMeshesRay(vec3 ro, vec3 rd, float tMin, float tMax, uint numMeshes,
                  out float hitT, out vec3 hitN, out uint hitMatId) {
    uint ignored;
    return hitMeshesRay(ro,rd,tMin,tMax,numMeshes,hitT,hitN,hitMatId,ignored);
}
#endif // MESH_GLSL

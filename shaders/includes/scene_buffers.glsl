layout(std430, set = 0, binding = 23) readonly buffer CameraHistory {
    vec4 prevCamPos; // w = sensor height / focal length
    vec4 prevCamTarget; // w = axial focus distance
    uint parity;        // Which history images hold the previous frame
    uint totalFrames;   // Screen sampling sequence, fixed in Stable mode
    uint historyCap;    // Max history age this frame (small while things move)
    uint immediate;
    vec4 projector; // xyz = projector optics, w = camera lens radius
    uint sourcePrimitive;
    uint lensSampling; // 0 full, 1 meshes, 2 meshes and analytic objects
    uint lensSamples;
    uint flags;
    uint fieldFrame;
} cam;

// Push constants - 128 bytes (aligned to 16)
// IMPORTANT: Must match C++ RayPushConstants exactly!
layout(push_constant) uniform PushConstants {
    // Row 0: 16 bytes
    uint width;
    uint height;
    uint numPatches;
    uint numBVHNodes;
    // Row 1: 16 bytes
    vec3 camPos;
    uint frameIndex;
    // Row 2: 16 bytes
    vec3 camTarget;
    uint numInstances;
    // Row 3: 16 bytes
    uint numCSGPrimitives;
    uint numCSGNodes;
    uint numCSGRoots;
    uint numCSGBVHNodes;
    // Row 4: 16 bytes
    uint numMaterials;
    uint numLights;
    float sunAngularRadius;  // In radians
    uint floorEnabled;       // Scene-defined floor
    // Row 5: 16 bytes
    float floorY;            // Floor Y position
    uint floorMaterialId;    // Floor material index
    uint numEmissiveLights;  // Number of emissive area lights
    uint numSpotLights;      // Number of spotlights
    // Row 6: 16 bytes
    float bgR, bgG, bgB;     // Scene background for rays that miss (when no sky)
    float skyAmbient;        // Sky ambient contribution (0 = no ambient)
    // Row 7: 16 bytes
    uint qualityLevel;       // 0=Draft, 1=Preview, 2=Final
    uint updateGI;           // Field pass, 0 for display
    uint numMeshBVHNodes;    // Tessellated mesh BVH (0 = no meshes)
    uint causticPasses;      // Effective sheet passes in the caustic hash, 8.8 fixed point
} pc;

// CSG primitive data (must match CPU struct)
struct CSGPrimitive {
    float x, y, z;          // center
    uint type;              // 0=sphere, 1=box, 2=cylinder, 3=cone, 4=torus
    float param0;           // sphere: radius, box: halfX, cyl/cone: radius, torus: majorR
    float param1;           // box: halfY, cyl/cone: height, torus: minorR
    float param2;           // box: halfZ
    float _pad;
};

// CSG node data (must match CPU struct)
struct CSGNode {
    uint type;              // 0=primitive, 1=union, 2=intersect, 3=subtract
    uint left;              // primitive index (type=0) or left child node index
    uint right;             // right child node index (unused for type=0)
    uint materialId;
};

layout(std430, set = 0, binding = 6) readonly buffer CSGPrimitiveBuffer {
    CSGPrimitive csgPrimitives[];
};

layout(std430, set = 0, binding = 7) readonly buffer CSGNodeBuffer {
    CSGNode csgNodes[];
};

layout(std430, set = 0, binding = 8) readonly buffer CSGRootBuffer {
    uint csgRoots[];
};

// Material data (must match CPU struct)
#include "surface_material.glsl"

layout(std430, set = 0, binding = 9) readonly buffer MaterialBuffer {
    Material materials[];
};

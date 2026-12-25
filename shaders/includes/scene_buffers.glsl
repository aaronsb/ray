layout(std430, set = 0, binding = 5) readonly buffer CameraHistory {
    vec4 prevCamPos; // w = sensor height / focal length
    vec4 prevCamTarget; // w = axial focus distance
    vec4 projector; // xyz = projector optics, w = camera lens radius
    uint sourcePrimitive;
    uint lensSampling; // 0 full, 1 meshes, 2 meshes and analytic objects
    uint lensSamples;
    uint pose; // last geometry change, independent of camera motion
    vec4 camUp, prevCamUp; // xyz = up, which with the direction gives the right and the top of the picture. In camUp w = how often trees came late, see cellSun
    vec4 gridOrigin; // w holds the bits of one plus the field frame of the last light change
    vec4 gridScale;
    uint changedCells[16];
    uint probe[]; // Fixed RGBA8 cube, optional owner table and local RGBA16F cubes
} cam;

// Push constants - 128 bytes (aligned to 16)
// IMPORTANT: Must match C++ RayPushConstants exactly!
layout(push_constant) uniform PushConstants {
    // Row 0: 16 bytes
    uint width;
    uint height;
    uint pixelStride;
    uint sliceCount;
    // Row 1: 16 bytes
    vec3 camPos;
    uint fieldFrame;
    // Row 2: 16 bytes
    vec3 camTarget;
    uint sliceIndex;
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
    uint fieldFlags;
    uint updateGI;           // Field pass, 0 for display
    uint numMeshes;    // Local mesh asset count
    uint causticPasses;      // Completed photon passes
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

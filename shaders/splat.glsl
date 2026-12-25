// Local axes match the Ray scene. The SH coefficients retain the capture's axes.
layout(push_constant) uniform View {
    vec3 eye; float focal;
    vec3 right; uint width;
    vec3 down; uint height;
    vec3 forward; uint count;
    vec3 x; uint pass;
    vec3 y; float gain;
    vec3 z; uint meshes;
    vec4 plane;
} view;
layout(std430,binding=0) readonly buffer Centers { vec4 center[]; };
#ifndef SORT_ACCESS
#define SORT_ACCESS readonly // only the sort pass writes
#endif
layout(std430,binding=2) SORT_ACCESS buffer Sort {
    uvec4 draw[16]; // batches from near to far, see rasterSplats in splat.cpp
    uvec4 drawn;    // all of them together
    uint starts[20]; // where each batch begins, before the sorting as a share of the list in 24 bits
    uint bins[65536];
    uint indices[]; // depth keys followed by the sorted point IDs
};

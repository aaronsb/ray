// Per-frame output of pass 25, read by splat_vertex. Unlike a mesh sample,
// this has no object-space copy, UV, normal, material or SH coefficients.
// std430 stride 32, also used by the level SplatPass allocation in splat.cpp.
struct LevelDraw {
    vec4 xx;   // xx, xy, xz, yy
    vec2 yy;   // yz, zz
    uvec2 rgb; // half pairs (red, green), (blue, kind) with sheet -.25, plain 0, seeded crown [.125,.25), cloud 1
};

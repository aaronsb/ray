// Per-frame output of pass 25, read by splat_vertex. Unlike a mesh sample,
// this has no object-space copy, UV, normal, material or SH coefficients.
// std430 stride 32, also used by the level SplatPass allocation in splat.cpp.
struct LevelDraw {
    vec4 xx;   // xx, xy, xz, yy
    vec2 yy;   // yz, zz
    uvec2 rgb; // half pairs (red, green), (blue, cloud flag)
};

// The depth that gives a piece of cloud its size in the picture. A Gaussian is
// drawn as a flat ellipse, with the scale at its middle. That is wrong for a wide
// sheet overhead, whose middle lies beside the picture: its near half is large
// and its far half, the one in view, is small. The scale at two standard
// deviations further away puts that edge where it belongs.
float drawnDepth(mat3 cov, vec3 forward, float z, vec2 slope, float focal, vec2 screen) {
    vec2 beside = abs(slope)*focal/(.5*screen); // 1 at the edge of the picture
    return z+2.*smoothstep(1.,1.5,max(beside.x,beside.y))*sqrt(max(0.,dot(forward,cov*forward)));
}

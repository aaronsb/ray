#version 460
#include "tile_dither.glsl"
layout(location=4) flat in vec2 interval;
layout(location=0) in vec2 uv;
layout(location=1) flat in vec4 color;
layout(location=2) flat in vec3 surface;
layout(location=3) flat in vec3 lean;
layout(location=0) out vec4 rgb;
layout(location=1) out vec4 geometry;
layout(constant_id=1) const bool towardZero = true; // how the card rounds
#include "splat_share.glsl"
#include "splat_lean.glsl"
layout(std430,binding=13) readonly buffer Hits { float header[5]; uint primary[]; };
void main() {
    if (interval.x > 0. || interval.y < 1.) {
        float sampleAt = tileSample(gl_FragCoord.xy);
        if (sampleAt < interval.x || sampleAt >= interval.y) discard;
    }
    if (surface.y < -1.5) {
        // Levels mix with traced surfaces, so each pixel compares depths. The depth
        // buffer has dropped most of what is hidden, see traced_depth.glsl.
        float front = abs(uintBitsToFloat(primary[4u*(uint(gl_FragCoord.y)*uint(surface.z)+uint(gl_FragCoord.x))]));
        if (front != 0. && leaningDepth(surface.x,lean,uv) > front) discard;
    }
    // Above 1 it is how much cloud there is in the middle, see sampleLight.
    float a = exp(-.5*dot(uv,uv));
    a = min(.99,color.a > 1. ? 1.-exp(-(color.a-1.)*a) : color.a*a);
    if (a<1./255.) discard;
    // Premultiplied, and the images gather the transmittance, see splat_share.glsl.
    float covers = a-splatShare(floatBitsToUint(uv.x),floatBitsToUint(uv.y),towardZero);
    rgb = vec4(a*color.rgb,covers);
    // The image holds half floats, which end at 65504, so far land counts in
    // units of 2 km. splat_resolve.comp turns them back.
    float unit = surface.y < -1.5 ? 1./2048. : 1.;
    geometry = surface.x < 0. || surface.y < -2.5 ? vec4(0.) : vec4(a*vec3(unit*surface.x,surface.yz),covers);
    // The square tells how far the depths in a pixel spread. Beyond 524 km it
    // no longer fits, and the mean has to do.
    if (surface.y < -1.5 && surface.y >= -2.5) geometry.y = a*min(65504.,unit*unit*surface.x*surface.x);
}

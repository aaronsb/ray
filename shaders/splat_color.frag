#version 460
layout(location=0) in vec2 uv;
layout(location=4) in vec4 pattern;
layout(location=5) flat in float ordered;
layout(location=6) in float volumeZ;
layout(location=1) flat in vec4 color;
layout(location=2) flat in vec3 surface;
layout(location=3) flat in vec3 lean;
layout(location=0) out vec4 rgb;
layout(location=1) out vec4 geometry;
layout(constant_id=1) const bool towardZero = true; // how the card rounds
#include "splat_share.glsl"
#include "splat_lean.glsl"
layout(std430,binding=13) readonly buffer Hits { float header[5]; uint primary[]; };
// Two scales of local reflectance variation. Each band has zero mean
// in expectation and fades as the footprint approaches a cell width.
float sheetBand(vec2 at) {
    uvec2 cell = uvec2(ivec2(floor(at)));
    const uint x = 0x8da6b343u, y = 0xd8163841u;
    uvec4 a = cell.x*x + cell.y*y + uvec4(0,x,y,x+y);
    a = (a ^ (a >> 16)) * 0x7feb352du;
    vec4 h = vec4((a ^ (a >> 15)) * 0x846ca68bu) * (2./4294967296.)-1.;
    vec2 f = fract(at);
    f = f*f*(3.-2.*f);
    vec2 row = mix(h.xz,h.yw,f.x);
    return mix(row.x,row.y,f.y);
}

// Two independently filtered bands in a volume. All taps are stable
// under camera motion. A shape supplies contrast, never a coverage mask.
float volumeBand(vec3 p) {
    float z = floor(p.z), t = p.z-z;
    vec2 q = p.xy+z*vec2(73.,157.);
    return mix(sheetBand(q),sheetBand(q+vec2(73.,157.)),t*t*(3.-2.*t));
}

void main() {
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
    float detail = 0., light = a;
    if (surface.y == -2.25 && pattern.z > 0.) {
        detail = .6*pattern.z*sheetBand(1.9*pattern.xy);
        if (pattern.w > 0.)
            detail += .4*pattern.w*sheetBand(3.4*mat2(.8,-.6,.6,.8)*pattern.xy);
        // Modulate premultiplied light and coverage separately to avoid
        // a positive bias from multiplying two correlated noise terms.
        detail = clamp(2.35*detail,-1.,1.);
        light *= 1.+.92*detail;
        a += .92*a*(1.-a)*detail;
    }
    // Premultiplied, and the images gather the transmittance, see splat_share.glsl.
    float covers = a-splatShare(floatBitsToUint(uv.x),floatBitsToUint(uv.y),towardZero);
    vec3 tint = color.rgb;
    if (surface.y == -1.75 && pattern.z < 5.) {
        vec3 sheetSample = pattern.xyz;
        float change = .11*(1.-smoothstep(.5,5.,sheetSample.z))*sheetBand(.23*sheetSample.xy);
        if (sheetSample.z < 1.7)
            change += .28*(1.-smoothstep(.09,1.7,sheetSample.z))*sheetBand(1.04*mat2(.6,.8,-.8,.6)*sheetSample.xy+vec2(.27,.68));
        tint *= 1.+change;
    }
    if (surface.y == -2.125 && (pattern.z > 0. || pattern.w > 0.)) {
        vec3 q = vec3(pattern.xy,volumeZ);
        float contrast = 0.;
        if (pattern.z > 0.) contrast += pattern.z*volumeBand(1.8*q);
        if (pattern.w > 0.) contrast += pattern.w*volumeBand(3.8*q.zxy+vec3(.3,.6,.2));
        // Limit isolated bright tips during motion.
        light *= 1.+clamp(.87*contrast,-.55,.55);
    }
    if (ordered > 0.) {
        // A single centred 4x4 Bayer pattern across all overlapping
        // crowns. Never phase it by frame or sample the depth mask.
        uvec2 p = uvec2(gl_FragCoord.xy);
        uint x = p.x ^ p.y;
        uint rank = ((x & 1u)<<3) | ((p.y & 1u)<<2) | (x & 2u) | ((p.y>>1)&1u);
        light *= 1.+ordered*((float(rank)-7.5)/7.5);
    }
    rgb = vec4(light*tint,covers);
    // The image holds half floats, which end at 65504, so far land counts in
    // units of 2 km. splat_resolve.comp turns them back.
    float unit = surface.y < -1.5 ? 1./2048. : 1.;
    geometry = surface.x < 0. || surface.y < -2.5 ? vec4(0.) : vec4(a*vec3(unit*surface.x,surface.yz),covers);
    // The square tells how far the depths in a pixel spread. Beyond 524 km it
    // no longer fits, and the mean has to do.
    if (surface.y < -1.5 && surface.y >= -2.5) geometry.y = a*min(65504.,unit*unit*surface.x*surface.x);
}

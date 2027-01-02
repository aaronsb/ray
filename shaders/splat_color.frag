#version 460
layout(location=0) in vec2 uv;
layout(location=4) in vec4 pattern;
layout(location=5) flat in float detailWeight;
layout(location=6) in float volumeZ;
layout(location=7) flat in vec3 layerOffset;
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

// Trilinear body-space bands. Wrap lattice *corners*, including the
// positive neighbours of the final cell, at the same 65,536 metre period
// as the split camera origin. The cube-face subdivision has no phase here.
float coverBand(vec3 at, int exponent) {
    int span = 1<<exponent;
    vec3 p = at/float(span);
    vec3 t = fract(p);
    t = t*t*(3.-2.*t);
    uint mask = 65535u>>exponent;
    uvec3 a = uvec3(ivec3(floor(p))) & mask, b = (a+1u) & mask;
    uvec4 h = uvec4(a.x,b.x,a.x,b.x)*0x8da6b343u + uvec4(a.y,a.y,b.y,b.y)*0xd8163841u;
    vec2 row;
    for (int k=0;k<2;++k) {
        uvec4 s = h + (k==0 ? a.z : b.z)*0xcb1ab31fu + uint(span);
        s = (s ^ (s >> 16))*0x7feb352du;
        vec4 value = vec4((s ^ (s >> 15))*0x846ca68bu)*(2./4294967296.)-1.;
        vec2 x = mix(value.xz,value.yw,t.x);
        row[k] = mix(x.x,x.y,t.y);
    }
    return mix(row.x,row.y,t.z);
}

// Adjacent octaves share one lattice through the handoff. Integer
// rotations preserve the body wrap, with columns of length three.
float coverOctave(vec3 at, int level) {
    const mat3 turn = mat3(1.,2.,2., -2.,2.,-1., -2.,-1.,2.);
    vec3 q = (level&1)==0 ? vec3(at.yz,-at.x) : at;
    return coverBand(turn*q,2+level);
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
    if (surface.y == -1.75 && pattern.w > 0.) {
        // Project coarse structure below, fine structure above. The two
        // move relative to one another with incidence. Keep opacity intact.
        uint code = uint(round(pattern.w))-1u; // zero is a valid pair of gains
        vec2 gains = vec2(code&7u,code>>3)/7.;
        float pixel = pattern.z;
        vec3 at = vec3(pattern.xy,volumeZ);
        // The angle controls relief, while pixel width selects scales.
        // Fading both by incidence left a bare band above the near field.
        vec3 top = at-layerOffset;
        float lod = detailWeight;
        int level = int(lod);
        float t = smoothstep(0.,1.,fract(lod));
        vec2 w = normalize(vec2(1.-t,t)); // preserve variance through the blend
        float grain = w.x*coverOctave(top,level);
        if (w.y > 0.) grain += w.y*coverOctave(top,level+1);
        // As more independent patches fall inside the footprint,
        // retain their mean and reduce contrast towards the horizon.
        float contrast = inversesqrt(1.+1.5*max(0.,pixel-.22));
        float value = (.22+.26*gains.y)*grain*contrast*(1.-smoothstep(80.,320.,pixel));
        if (pixel < 19.) value += .40*gains.x*(1.-smoothstep(5.,19.,pixel))*coverBand(at+layerOffset,5);
        if (pixel < 1.) value += .48*gains.y*(1.-smoothstep(.25,1.,pixel))*coverOctave(top,2);
        tint *= 1.+clamp(value,-.65,.65);
    } else if (surface.y == -1.75 && pattern.z < 5.) {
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
    if ((surface.y == -2.25 || surface.y == -2.125) && detailWeight > 0.) {
        // A single centred 4x4 Bayer pattern across all overlapping
        // crowns. Never phase it by frame or sample the depth mask.
        uvec2 p = uvec2(gl_FragCoord.xy);
        uint x = p.x ^ p.y;
        uint rank = ((x & 1u)<<3) | ((p.y & 1u)<<2) | (x & 2u) | ((p.y>>1)&1u);
        light *= 1.+detailWeight*((float(rank)-7.5)/7.5);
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

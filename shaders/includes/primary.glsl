// The visibility plane packs depth, octahedral normal, surface and material
// into one 16-byte entry. Export can resume a path at that exact boundary.
uint packPrimaryNormal(vec3 n) {
    n /= max(1.e-20, dot(abs(n),vec3(1.)));
    if (n.z < 0.) n.xy = (1.-abs(n.yx))*mix(vec2(-1.),vec2(1.),greaterThanEqual(n.xy,vec2(0.)));
    return packSnorm2x16(n.xy);
}

// Light of any brightness in one word: 9 bits for each channel and 5 for the
// exponent they share. 0 is black. For the disc of the sun, see discShare().
#define LIGHT_PACKED // field/lakes.glsl brings the same for shaders without this file
uint packLight(vec3 c) {
    float peak = max(c.r,max(c.g,c.b));
    if (peak < 1.e-4) return 0u;
    float e = clamp(ceil(log2(peak)),-15.,16.);
    uvec3 m = uvec3(clamp(c*exp2(-e),0.,1.)*511.+.5);
    return m.r | m.g << 9 | m.b << 18 | uint(e+15.) << 27;
}
vec3 unpackLight(uint bits) {
    return vec3(bits & 511u,bits >> 9 & 511u,bits >> 18 & 511u)/511.*exp2(float(bits >> 27)-15.);
}

vec3 primaryNormal(uint packed) {
    vec2 v = unpackSnorm2x16(packed);
    vec3 n = vec3(v,1.-abs(v.x)-abs(v.y));
    if (n.z < 0.) n.xy = (1.-abs(n.yx))*mix(vec2(-1.),vec2(1.),greaterThanEqual(n.xy,vec2(0.)));
    return normalize(n);
}

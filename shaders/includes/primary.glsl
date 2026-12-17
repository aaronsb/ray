// The visibility plane packs depth, octahedral normal, surface and material
// into one 16-byte entry. Export can resume a path at that exact boundary.
uint packPrimaryNormal(vec3 n) {
    n /= max(1.e-20, dot(abs(n),vec3(1.)));
    if (n.z < 0.) n.xy = (1.-abs(n.yx))*mix(vec2(-1.),vec2(1.),greaterThanEqual(n.xy,vec2(0.)));
    return packSnorm2x16(n.xy);
}

vec3 primaryNormal(uint packed) {
    vec2 v = unpackSnorm2x16(packed);
    vec3 n = vec3(v,1.-abs(v.x)-abs(v.y));
    if (n.z < 0.) n.xy = (1.-abs(n.yx))*mix(vec2(-1.),vec2(1.),greaterThanEqual(n.xy,vec2(0.)));
    return normalize(n);
}

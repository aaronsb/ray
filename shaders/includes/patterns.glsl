// Coordinate-only value noise, matching SceneMath. No frame or camera seed.
uint latticeHash(uint n) {
    n ^= n >> 16;
    n *= 0x7feb352du;
    n ^= n >> 15;
    n *= 0x846ca68bu;
    return n ^ (n >> 16);
}

float latticeValue(ivec3 cell, uint seed) {
    uvec3 p = uvec3(cell);
    return float(latticeHash(latticeHash(latticeHash(p.x ^ seed) + p.y) + p.z) >> 8) / 16777216.;
}

float valueNoise(vec3 p, uint seed) {
    ivec3 i = ivec3(floor(p));
    vec3 f = smoothstep(vec3(0.), vec3(1.), fract(p));
    return mix(
        mix(mix(latticeValue(i, seed), latticeValue(i+ivec3(1,0,0), seed), f.x),
            mix(latticeValue(i+ivec3(0,1,0), seed), latticeValue(i+ivec3(1,1,0), seed), f.x), f.y),
        mix(mix(latticeValue(i+ivec3(0,0,1), seed), latticeValue(i+ivec3(1,0,1), seed), f.x),
            mix(latticeValue(i+ivec3(0,1,1), seed), latticeValue(i+ivec3(1,1,1), seed), f.x), f.y),
        f.z);
}

vec3 surfaceColor(Material m, vec3 localPoint) {
    vec3 a = vec3(m.r,m.g,m.b);
    if (m.type < MAT_CHECKER) return a;
    vec3 p = localPoint * m.frequency + vec3(m.offsetX,m.offsetY,m.offsetZ);
    vec3 b = vec3(m.r2,m.g2,m.b2);
    if (m.type == MAT_CHECKER) return checkerPattern(p, 1., a, b);
    if (m.type == MAT_STRIPES) return mix(a, b, step(.5,fract(p.x)));
    if (m.type == MAT_NOISE) return mix(a,b,valueNoise(p,m.seed));
    float sum = 0.;
    for (int i=0; i<5; ++i) {
        float frequency = exp2(float(i));
        sum += valueNoise(p*frequency,m.seed)/frequency;
    }
    float vein = abs(sin(3.141593*p.x+4.*sum));
    return mix(a,b,1.-smoothstep(.03,.4,vein));
}

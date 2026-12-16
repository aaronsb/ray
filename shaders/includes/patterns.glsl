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

// A cut through interlocking grains. Warp both scales in object space so
// the mineral boundaries stay attached to a moving or instanced solid.
vec3 graniteColor(vec3 p, uint seed, vec3 dark, vec3 light) {
    float grit = valueNoise(p * 3.7, seed);
    vec3 q = p + .38 * vec3(valueNoise(p * 1.31, seed + 1u),
                              valueNoise(p * 1.73, seed + 2u), grit);
    // Blend jittered lattice sites only along the narrow grain boundaries.
    ivec3 cell = ivec3(floor(q));
    vec3 f = fract(q);
    vec3 color = vec3(0.);
    float weights = 0.;
    for (int i = 0; i < 8; ++i) {
        ivec3 corner = ivec3(i & 1, (i >> 1) & 1, i >> 2);
        uvec3 c = uvec3(cell + corner);
        uint h = latticeHash(latticeHash(latticeHash(c.x ^ seed) + c.y) + c.z);
        vec3 jitter = vec3((uvec3(h) >> uvec3(0,8,16)) & 255u) / 255. - .5;
        vec3 d = f - vec3(corner) - .56 * jitter;
        float weight = exp2(-19. * dot(d,d));
        float tone = float(h >> 24) / 255.;
        // Mica, cool grey quartz and pale feldspar.
        vec3 crystal = tone < .19 ? mix(dark, light, tone * .24)
                     : tone < .56 ? mix(dark, light.zyx, tone * .73)
                     : mix(dark, light, tone);
        color += weight * crystal;
        weights += weight;
    }
    float fleck = smoothstep(.16,.31,grit);
    return mix(dark, color / weights, fleck * (.64 + .36 * grit));
}

vec3 surfaceColor(Material m, vec3 localPoint) {
    vec3 a = vec3(m.r,m.g,m.b);
    if (m.type < MAT_CHECKER) return a;
    vec3 p = localPoint * m.frequency + vec3(m.offsetX,m.offsetY,m.offsetZ);
    vec3 b = vec3(m.r2,m.g2,m.b2);
    if (m.type == MAT_CHECKER) return checkerPattern(p, 1., a, b);
    if (m.type == MAT_STRIPES) return mix(a, b, step(.5,fract(p.x)));
    if (m.type == MAT_NOISE) return mix(a,b,valueNoise(p,m.seed));
    if (m.type == MAT_GRANITE) return graniteColor(p,m.seed,a,b);
    float sum = 0.;
    for (int i=0; i<5; ++i) {
        float frequency = exp2(float(i));
        sum += valueNoise(p*frequency,m.seed)/frequency;
    }
    float vein = abs(sin(3.141593*p.x+4.*sum));
    return mix(a,b,1.-smoothstep(.03,.4,vein));
}

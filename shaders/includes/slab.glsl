// What the tests of boxes share: they divide by the direction of a ray.
#ifndef SLAB_GLSL
#define SLAB_GLSL

// A ray along an axis stays at one place on the other axes, where its direction
// is zero. Dividing by that would give NaN sooner or later. There the question
// is only whether the place lies beside the box.
bvec3 staysPut(vec3 rd) { return lessThan(abs(rd),vec3(1e-12)); }

// Two boxes may touch in the plane of the ray, and both their faces are rounded.
// `slack` is wider than that rounding, about four steps of a float, so that the
// ray meets one of them. For the bounds of shapes this matters from about 2,000
// units on, where CSGBVH's margin gets lost. The bounds of meshes have none.
bool passesBeside(vec3 place, vec3 half_, float slack, bvec3 still) {
    return any(greaterThan(mix(vec3(0.),abs(place),still),half_+slack));
}
float roundingAt(vec3 a, vec3 b) {
    vec3 far = abs(a)+abs(b);
    return 5e-7*max(max(far.x,far.y),far.z);
}

bool hitAABB(vec3 bmin, vec3 bmax, vec3 ro, vec3 rd, float tMin, float tMax) {
    vec3 invD = 1.0 / rd;
    vec3 t0 = (bmin - ro) * invD;
    vec3 t1 = (bmax - ro) * invD;
    vec3 tNear = min(t0, t1);
    vec3 tFar = max(t0, t1);
    bvec3 still = staysPut(rd);
    if (any(still)) {
        vec3 middle = .5*(bmin+bmax), half_ = .5*(bmax-bmin);
        if (passesBeside(ro-middle,half_,roundingAt(ro,abs(middle)+half_),still)) return false;
        tNear = mix(tNear,vec3(-1e30),still);
        tFar = mix(tFar,vec3(1e30),still);
    }
    float tEnter = max(max(tNear.x, tNear.y), max(tNear.z, tMin));
    float tExit = min(min(tFar.x, tFar.y), min(tFar.z, tMax));
    return tEnter <= tExit;
}
#endif

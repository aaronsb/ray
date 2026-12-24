// What the tests of boxes share: they divide by the direction of a ray.
#ifndef SLAB_GLSL
#define SLAB_GLSL

// A ray along an axis stays at one place on the other axes, where its direction
// is zero, or next to it once a shape's rotation was taken out. Dividing by zero
// gives infinity, and later NaN. So there the direction becomes 1e-20, which
// only asks whether the place lies beside the box.
bvec3 staysPut(vec3 rd) {
    vec3 a = abs(rd);
    return lessThan(a,vec3(2e-7*max(max(a.x,a.y),a.z)));
}
vec3 divisible(vec3 rd, bvec3 still) { return mix(rd,vec3(1e-20),still); }

// Two boxes may touch in the plane of the ray, and both their faces are rounded.
// On an axis where the ray stays put, boxes are therefore wider by this much, a
// few steps of a float at the coordinates of ray and box, so that the ray meets
// one of them. Light starts at least 1e-4 from a face, and this stays below that
// up to about 250 units from the origin. Further out, a ray along the face it
// left can meet that face again, but such a ray carries no light.
//
// CSGBVH gives the bounds of shapes a margin of 1e-4. It gets lost in rounding
// from about 2,000 units on, so the bounds are widened as well.
float roundingAt(vec3 a, vec3 b) {
    vec3 far = abs(a)+abs(b);
    return 2e-7*max(max(far.x,far.y),far.z);
}
// The bounds of meshes have no margin, and a ray that comes to them brings the
// rounding of the place where the mesh stands.
float placeRounding(vec3 place) {
    vec3 far = abs(place);
    return 1e-6*max(max(far.x,far.y),far.z);
}

bool hitAABB(vec3 bmin, vec3 bmax, vec3 ro, vec3 rd, float tMin, float tMax) {
    bvec3 still = staysPut(rd);
    vec3 invD = 1.0 / divisible(rd, still);
    vec3 slack = mix(vec3(0.), vec3(roundingAt(ro, max(abs(bmin), abs(bmax)))), still);
    vec3 t0 = (bmin - slack - ro) * invD;
    vec3 t1 = (bmax + slack - ro) * invD;
    vec3 tNear = min(t0, t1);
    vec3 tFar = max(t0, t1);
    float tEnter = max(max(tNear.x, tNear.y), max(tNear.z, tMin));
    float tExit = min(min(tFar.x, tFar.y), min(tFar.z, tMax));
    return tEnter <= tExit;
}
#endif

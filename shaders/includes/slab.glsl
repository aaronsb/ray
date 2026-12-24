// What the tests of boxes share: they divide by the direction of a ray.
#ifndef SLAB_GLSL
#define SLAB_GLSL

// A ray along an axis has a zero in its direction. Infinity minus infinity, or
// infinity times zero for a ray within the plane of a face, would give NaN. The
// sum rounds back to every direction that is not next to zero. Boxes and their
// bounds share it, so a ray between two boxes that touch meets one of them.
vec3 offAxis(vec3 rd) { return rd + 1e-20; }

bool hitAABB(vec3 bmin, vec3 bmax, vec3 ro, vec3 rd, float tMin, float tMax) {
    vec3 invD = 1.0 / offAxis(rd);
    vec3 t0 = (bmin - ro) * invD;
    vec3 t1 = (bmax - ro) * invD;
    vec3 tNear = min(t0, t1);
    vec3 tFar = max(t0, t1);
    float tEnter = max(max(tNear.x, tNear.y), max(tNear.z, tMin));
    float tExit = min(min(tFar.x, tFar.y), min(tFar.z, tMax));
    return tEnter <= tExit;
}
#endif

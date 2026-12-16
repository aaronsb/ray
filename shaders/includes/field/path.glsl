// One 512-bit dependency mask per 16-ray batch. The edge voxels extend
// to infinity. Crossing at most seven planes on each axis covers a segment,
// including the empty part of a miss where a new blocker could appear.
shared uint batchPath[256];

void recordSegment(vec3 origin, vec3 direction, float distanceToHit) {
    if (pc.updateGI != 2u || distanceToHit <= 0.) return;
    vec3 start = (origin - cam.gridOrigin.xyz) * cam.gridScale.xyz;
    vec3 delta = direction * cam.gridScale.xyz * distanceToHit;
    ivec3 cell = ivec3(clamp(start,0.,7.));
    ivec3 end = ivec3(clamp(start+delta,0.,7.));
    ivec3 stride = sign(end-cell);
    uint base = gl_LocalInvocationIndex & ~15u;
    for (int i=0; i<22; ++i) {
        uint bit = uint(cell.x + 8*cell.y + 64*cell.z);
        atomicOr(batchPath[base + bit/32u],1u << (bit%32u));
        if (all(equal(cell,end))) break;
        vec3 boundary = vec3(cell+max(stride,ivec3(0)));
        vec3 crossing = mix((boundary-start)/delta,vec3(2.),equal(cell,end));
        int axis = crossing.x <= crossing.y ? 0 : 1;
        if (crossing.z < crossing[axis]) axis = 2;
        cell[axis] += stride[axis];
    }
}

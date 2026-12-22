// Base-color images for OBJ meshes. A scene without images compiles these
// lookups out of the pipeline.
layout(constant_id = 4) const bool imageTextures = false;

// Three words per image (first texel, width and height), then RGBA8 texels
// from the top row down.
layout(std430, set = 0, binding = 18) readonly buffer ImageBuffer {
    uint imageWords[];
};

bool hasImage(Material m) {
    return imageTextures && m.type == MAT_DIFFUSE && m.baseMap != 0u;
}

vec3 imageTexel(uint first, uvec2 size, ivec2 p) {
    uvec2 q = uvec2(p + ivec2(size)) % size;
    return pow(unpackUnorm4x8(imageWords[first + q.y*size.x + q.x]).rgb, vec3(2.2));
}

// Bilinear with repeat wrapping, filtered in linear light. OBJ places v = 0
// at the bottom of the image.
vec3 sampleImage(uint image, vec2 uv) {
    uint entry = 3u*(image-1u);
    uint first = imageWords[entry];
    uvec2 size = uvec2(imageWords[entry+1u],imageWords[entry+2u]);
    uv = fract(uv);
    vec2 pos = vec2(uv.x,1.-uv.y)*vec2(size) - .5;
    ivec2 p = ivec2(floor(pos));
    vec2 w = fract(pos);
    return mix(mix(imageTexel(first,size,p),imageTexel(first,size,p+ivec2(1,0)),w.x),
               mix(imageTexel(first,size,p+ivec2(0,1)),imageTexel(first,size,p+1),w.x),w.y);
}

const uint noFace = 0xffffffffu;

// Image color at a world point on a triangle. The coordinates come from
// the point itself, so camera hits and baked points agree.
vec3 imageColor(uint image, uint instance, uint face, vec3 p) {
    if (face == noFace) return vec3(1.);
    MeshInstance inst = meshInstances[instance];
    vec4 wp = vec4(p,1.);
    MeshTriangle tri = meshTris[face];
    MeshVertex a = meshVerts[tri.v0], b = meshVerts[tri.v1], c = meshVerts[tri.v2];
    vec3 ab = b.posNx.xyz-a.posNx.xyz, ac = c.posNx.xyz-a.posNx.xyz;
    vec3 ap = vec3(dot(inst.w2l0,wp),dot(inst.w2l1,wp),dot(inst.w2l2,wp)) - a.posNx.xyz;
    vec3 n = cross(ab,ac);
    float area2 = dot(n,n);
    vec2 weight = area2 > 0. ? vec2(dot(cross(ap,ac),n),dot(cross(ab,ap),n))/area2 : vec2(0.);
    return sampleImage(image, a.nyzUV.zw + weight.x*(b.nyzUV.zw-a.nyzUV.zw)
                                         + weight.y*(c.nyzUV.zw-a.nyzUV.zw));
}

// Triangle under a known surface point. Look along the normal from just
// above it, and widen the search if rounding moved the point.
uint meshFaceAt(uint instance, vec3 p, vec3 n, uint material) {
    MeshInstance inst = meshInstances[instance];
    for (float reach = .0005; reach < .1; reach *= 8.) {
        vec4 start = vec4(p+reach*n,1.);
        vec3 ro = vec3(dot(inst.w2l0,start),dot(inst.w2l1,start),dot(inst.w2l2,start));
        vec3 rd = -vec3(dot(inst.w2l0.xyz,n),dot(inst.w2l1.xyz,n),dot(inst.w2l2.xyz,n));
        float t;
        vec3 unused;
        uint face;
        if (hitLocalMesh(inst.meshId,ro,rd,0.,2.*reach,t,unused,face) &&
            (inst.materialId != 0xffffffffu || meshTris[face].materialId == material)) return face;
    }
    return noFace;
}

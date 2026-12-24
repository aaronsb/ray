// Pictures on surfaces: base colors and masks of OBJ meshes, and the texture
// sets of texture_set.glsl. A scene without them compiles this out.
#include "footprint.glsl"
layout(constant_id = 4) const bool imageTextures = false;
layout(constant_id = 13) const bool textureSets = false;

// Compressed in blocks, with mip levels. The first is white. Neighboring pixels
// may read different ones. The driver has to be told at each read, or a pixel
// gets the picture of another. tests/nonuniform.py checks that.
layout(set = 0, binding = 36) uniform texture2D pictures[];
layout(set = 0, binding = 37) uniform sampler pictureSampler;

// The pictures of an OBJ material (a color and a mask, 0 for none) or of a
// set. Matches PictureUse on the CPU.
struct PictureUse {
    uint color, mask;
    uint through;   // 1 for a pane, whose color is the light it lets through
    float perMeter; // pictures in a row
    float tint[3];  // one over the mean color
    // The relief, 0 for none. relief.glsl tells what these hold.
    uint normal, squares, rest;
    float allNormal[2], allSquares[3]; // over the whole set
    // Pieces such as stones, 0 for none, and colors for them.
    uint pieces, palette, colors;
    float bed;       // a joint that runs all the way across, or -1
    float pieceSize; // against the picture
    uint spare;
};
layout(std430, set = 0, binding = 18) readonly buffer ImageBuffer {
    uint firstSet; // after those of OBJ materials
    uint spareHead[3];
    PictureUse pictureUse[];
};

bool hasImage(Material m) {
    return imageTextures && m.type == MAT_DIFFUSE && m.baseMap != 0u;
}

bool hasSet(Material m) {
    return textureSets && m.type == MAT_DIFFUSE && m.surface != 0u;
}

// OBJ places v = 0 at the bottom of the image.
vec4 pictureAt(uint picture, vec2 uv, vec2 across, vec2 along) {
    const vec2 down = vec2(1.,-1.);
    return textureGrad(nonuniformEXT(sampler2D(pictures[nonuniformEXT(picture)],pictureSampler)),down*uv,down*across,down*along);
}

// Called by the ray traversal in mesh.glsl. True where a mask leaves a hole.
bool cutAway(uint face, vec2 at) {
    if (!imageTextures) return false;
    MeshTriangle tri = meshTris[face];
    Material m = materials[tri.materialId];
    if (!hasImage(m) || pictureUse[m.baseMap-1u].mask == 0u) return false;
    vec2 a = meshVerts[tri.v0].nyzUV.zw, b = meshVerts[tri.v1].nyzUV.zw, c = meshVerts[tri.v2].nyzUV.zw;
    vec2 uv = a + at.x*(b-a) + at.y*(c-a);
    // Always from the sharpest copy, or thin leaves would vanish far away.
    return textureLod(nonuniformEXT(sampler2D(pictures[nonuniformEXT(pictureUse[m.baseMap-1u].mask)],pictureSampler)),vec2(uv.x,-uv.y),0.).r < .5;
}

const uint noFace = 0xffffffffu;

// Barycentric weights of the second and third corner at a world point.
vec2 cornerWeights(uint instance, uint face, vec3 p) {
    MeshInstance inst = meshInstances[instance];
    vec4 wp = vec4(p,1.);
    MeshTriangle tri = meshTris[face];
    vec3 a = meshVerts[tri.v0].posNx.xyz;
    vec3 ab = meshVerts[tri.v1].posNx.xyz-a, ac = meshVerts[tri.v2].posNx.xyz-a;
    vec3 ap = vec3(dot(inst.w2l0,wp),dot(inst.w2l1,wp),dot(inst.w2l2,wp)) - a;
    vec3 n = cross(ab,ac);
    float area2 = dot(n,n);
    return area2 > 0. ? vec2(dot(cross(ap,ac),n),dot(cross(ab,ap),n))/area2 : vec2(0.);
}

// Texture coordinates at a world point on a triangle, and how they change with
// a step in the scene. They come from the point itself, so camera hits and
// baked points agree.
vec2 facePlace(uint instance, uint face, vec3 p, out vec3 perU, out vec3 perV) {
    MeshInstance inst = meshInstances[instance];
    MeshTriangle tri = meshTris[face];
    vec3 a = meshVerts[tri.v0].posNx.xyz;
    vec3 ab = meshVerts[tri.v1].posNx.xyz-a, ac = meshVerts[tri.v2].posNx.xyz-a, n = cross(ab,ac);
    vec2 uv = meshVerts[tri.v0].nyzUV.zw, b = meshVerts[tri.v1].nyzUV.zw-uv, c = meshVerts[tri.v2].nyzUV.zw-uv;
    float area2 = max(dot(n,n),1.e-30);
    vec3 first = cross(ac,n)/area2, second = cross(n,ab)/area2;
    vec3 localU = b.x*first+c.x*second, localV = b.y*first+c.y*second;
    perU = localU.x*inst.w2l0.xyz+localU.y*inst.w2l1.xyz+localU.z*inst.w2l2.xyz;
    perV = localV.x*inst.w2l0.xyz+localV.y*inst.w2l1.xyz+localV.z*inst.w2l2.xyz;
    vec2 weight = cornerWeights(instance,face,p);
    return uv + weight.x*b + weight.y*c;
}

// Image color at a world point. A ray of this width along d sees it.
vec3 imageColor(uint image, uint instance, uint face, vec3 p, vec3 n, vec3 d, float width) {
    if (face == noFace) return vec3(1.);
    vec3 perU, perV, across, along;
    vec2 uv = facePlace(instance,face,p,perU,perV);
    footprint(n,d,width,across,along);
    return pictureAt(pictureUse[image-1u].color,uv,vec2(dot(perU,across),dot(perV,across)),
                     vec2(dot(perU,along),dot(perV,along))).rgb;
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
        // Look past holes first. On the edge of one, take the card itself.
        for (int holes = inst.materialId == 0xffffffffu && imageTextures ? 1 : 0; holes >= 0; --holes)
            if (hitLocalMesh(inst.meshId,holes == 1,ro,rd,0.,2.*reach,t,unused,face) &&
                (inst.materialId != 0xffffffffu || meshTris[face].materialId == material)) return face;
    }
    return noFace;
}
